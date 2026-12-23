#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

// Dishonored2.exe 1.77.9.0 (Steam) - RVAs verified from Claude's build + delta (-0xC00)
static const uintptr_t RVA_FILTRO   = 0x449B20;  // arkCpntStunMine sensor/filter (signature verified)
static const uintptr_t RVA_RESOLVE  = 0x7B5200;  // handle -> entity (delta-adjusted)
static const uintptr_t RVA_ORIGEN   = 0x877630;  // entity -> position float[3] (delta-adjusted)
static const uintptr_t RVA_TELEPORT = 0x87C5E0;  // teleport(pos, mat3, bool) (signature verified)
static const uintptr_t RVA_GLOBAL   = 0x39A4690; // game global ptr (delta-adjusted)

typedef void (*FiltroFn)(uint8_t *mine, uint8_t *lista);
typedef void *(*ResolveFn)(void *mgr, uint32_t *handle);
typedef void (*OrigenFn)(void *entidad, float *xyz);
typedef void (*TeleportFn)(void *entidad, const float *pos, const float *mat3, int flag);

static uint8_t *g_base = NULL;
static FiltroFn g_stun = NULL;
static char g_log[MAX_PATH] = {0};
static char g_ini[MAX_PATH] = {0};
static float g_distancia = 0.5f;
static DWORD g_duracion = 300;

typedef struct Tiron {
    uint8_t *mine;
    uint32_t handle;
    float ini[3], fin[3];
    DWORD inicio;
    int pasos;
    int activo;
} Tiron;
static Tiron g_pull[16];

static void Log(const char *fmt, ...) {
    FILE *f = fopen(g_log, "a");
    if (!f) return;
    SYSTEMTIME st; GetLocalTime(&st);
    fprintf(f, "[%02u:%02u:%02u.%03u] ", st.wHour, st.wMinute, st.wSecond, st.wMilliseconds);
    va_list a; va_start(a, fmt); vfprintf(f, fmt, a); va_end(a);
    fputc('\n', f);
    fclose(f);
}

static void *Entidad(uint32_t handle) {
    __try {
        uint8_t *global = *(uint8_t **)(g_base + RVA_GLOBAL);
        if (!global) return NULL;
        return ((ResolveFn)(g_base + RVA_RESOLVE))(global + 0x3130B0, &handle);
    } __except(EXCEPTION_EXECUTE_HANDLER) {
        return NULL;
    }
}

static int LeerPos(void *ent, float out[3]) {
    __try {
        ((OrigenFn)(g_base + RVA_ORIGEN))(ent, out);
        return 1;
    } __except(EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

static void Avanzar(Tiron *t) {
    void *ent = Entidad(t->handle);
    if (!ent) { t->activo = 0; return; }
    DWORD pasado = GetTickCount() - t->inicio;
    float k = pasado >= g_duracion ? 1.0f : (float)pasado / (float)g_duracion;
    float k2 = k * k;
    float pos[3] = {
        t->ini[0] + (t->fin[0] - t->ini[0]) * k2,
        t->ini[1] + (t->fin[1] - t->ini[1]) * k2,
        t->ini[2] + (t->fin[2] - t->ini[2]) * k2
    };
    __try {
        float axis[9];
        memcpy(axis, (uint8_t *)ent + 0x30C, sizeof(axis));
        ((TeleportFn)(g_base + RVA_TELEPORT))(ent, pos, axis, 0);
        t->pasos++;
    } __except(EXCEPTION_EXECUTE_HANDLER) {
        t->activo = 0;
        Log("pull: exception teleporting ent=%p", ent);
        return;
    }
    if (k >= 1.0f) {
        Log("pull hecho: handle=%08X pasos=%d ms=%lu", t->handle, t->pasos, (unsigned long)pasado);
        t->activo = 0;
    }
}

static void Empezar(uint8_t *mine, uint8_t *lista) {
    DWORD ahora = GetTickCount();
    Tiron *libre = NULL;
    for (int i = 0; i < 16; i++) {
        Tiron *t = &g_pull[i];
        if (t->activo && t->mine == mine && (ahora - t->inicio) < 2000) return;
        if (!t->activo && !libre) libre = t;
    }
    if (!libre) return;

    uint32_t handle = 0;
    __try { handle = **(uint32_t **)lista; } __except(EXCEPTION_EXECUTE_HANDLER) { return; }
    void *ent = Entidad(handle);
    if (!ent) return;

    float m[3] = {0,0,0};
    float p[3] = {0,0,0};
    __try {
        float *mp = (float *)(*(uint8_t **)(mine + 0x10) + 0x300);
        m[0]=mp[0]; m[1]=mp[1]; m[2]=mp[2];
    } __except(EXCEPTION_EXECUTE_HANDLER) { return; }
    if (!LeerPos(ent, p)) return;

    float dx = p[0] - m[0], dy = p[1] - m[1];
    float d = sqrtf(dx * dx + dy * dy);
    if (d <= g_distancia || d > 25.0f) return;

    memset(libre, 0, sizeof(*libre));
    libre->mine = mine;
    libre->handle = handle;
    libre->ini[0]=p[0]; libre->ini[1]=p[1]; libre->ini[2]=p[2];
    libre->fin[0]=m[0] + dx / d * g_distancia;
    libre->fin[1]=m[1] + dy / d * g_distancia;
    libre->fin[2]=p[2];
    libre->inicio = ahora;
    libre->activo = 1;
    Log("pull start: handle=%08X d=%.2f (%.2f %.2f %.2f) -> (%.2f %.2f %.2f)", handle, d, p[0],p[1],p[2], libre->fin[0],libre->fin[1],libre->fin[2]);
}

static void HookStun(uint8_t *mine, uint8_t *lista) {
    g_stun(mine, lista);
    __try {
        if (*(int *)(mine + 0x2C) == 2) {
            uint32_t n = *(uint32_t *)(lista + 8) & 0xFFFFFF;
            if (n) Empezar(mine, lista);
        }
        for (int i = 0; i < 16; i++) {
            if (g_pull[i].activo && g_pull[i].mine == mine) Avanzar(&g_pull[i]);
        }
    } __except(EXCEPTION_EXECUTE_HANDLER) {
    }
}

static void SaltoAbsoluto(uint8_t *en, const void *destino) {
    const uint8_t jmp[6] = {0xFF, 0x25, 0, 0, 0, 0};
    memcpy(en, jmp, 6);
    memcpy(en + 6, &destino, 8);
}

static void *Enganchar(const char *nombre, uintptr_t rva, const uint8_t *firma, size_t n) {
    uint8_t *destino = g_base + rva;
    if (memcmp(destino, firma, n) != 0) {
        Log("%s: firma no coincide en %p, no se engancha.", nombre, destino);
        Log("  expected: %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X",
            firma[0],firma[1],firma[2],firma[3],firma[4],firma[5],firma[6],firma[7],firma[8],firma[9],firma[10],firma[11],firma[12],firma[13]);
        Log("  actual:   %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X",
            destino[0],destino[1],destino[2],destino[3],destino[4],destino[5],destino[6],destino[7],destino[8],destino[9],destino[10],destino[11],destino[12],destino[13]);
        return NULL;
    }
    uint8_t *tramp = (uint8_t *)VirtualAlloc(NULL, 64, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    if (!tramp) { Log("%s: VirtualAlloc fallo", nombre); return NULL; }
    memcpy(tramp, destino, n);
    SaltoAbsoluto(tramp + n, destino + n);
    return tramp;
}

static int Activar(uintptr_t rva, size_t n, const void *hook) {
    uint8_t *destino = g_base + rva;
    DWORD prot;
    if (!VirtualProtect(destino, n, PAGE_EXECUTE_READWRITE, &prot)) { Log("VirtualProtect fallo"); return 0; }
    SaltoAbsoluto(destino, hook);
    VirtualProtect(destino, n, prot, &prot);
    FlushInstructionCache(GetCurrentProcess(), destino, n);
    return 1;
}

static DWORD WINAPI Iniciar(LPVOID lp) {
    (void)lp;
    static const uint8_t fFiltro[14] = {0x48,0x8B,0xC4,0x48,0x89,0x48,0x08,0x55,0x56,0x57,0x41,0x54,0x41,0x55};
    static const uint8_t fTele[12]   = {0x48,0x83,0xEC,0x38,0xC7,0x44,0x24,0x20,0x00,0x00,0x00,0x00};

    g_base = (uint8_t *)GetModuleHandleA(NULL);
    HMODULE self = NULL;
    GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCSTR)&Iniciar, &self);
    if (self) GetModuleFileNameA(self, g_log, MAX_PATH);
    else GetModuleFileNameA((HMODULE)g_base, g_log, MAX_PATH);
    char *punto = strrchr(g_log, '.');
    if (punto) strcpy(punto, ".log");
    strcpy(g_ini, g_log);
    char *ext = strrchr(g_ini, '.');
    if (ext) strcpy(ext, ".ini");
    g_distancia = GetPrivateProfileIntA("HookMine", "DistanciaCm", 50, g_ini) / 100.0f;
    g_duracion  = GetPrivateProfileIntA("HookMine", "DuracionMs", 300, g_ini);

    Log("=== HookMine (pull) init base=%p dist=%.2fm dur=%lums ===", g_base, (double)g_distancia, (unsigned long)g_duracion);
    Log("RVAs: filtro=%p resolve=%p origen=%p teleport=%p global=%p", (void*)RVA_FILTRO,(void*)RVA_RESOLVE,(void*)RVA_ORIGEN,(void*)RVA_TELEPORT,(void*)RVA_GLOBAL);

    if (memcmp(g_base + RVA_TELEPORT, fTele, sizeof(fTele)) != 0) {
        Log("Teleport: firma no coincide en %p. Abort.", g_base + RVA_TELEPORT);
        return 0;
    }
    g_stun = (FiltroFn)Enganchar("STUN", RVA_FILTRO, fFiltro, sizeof(fFiltro));
    if (g_stun && Activar(RVA_FILTRO, sizeof(fFiltro), (const void *)&HookStun)) {
        Log("STUN enganchado OK. HookMine activo.");
    } else {
        Log("Could not hook STUN.");
    }
    return 0;
}

BOOL WINAPI DllMain(HINSTANCE dll, DWORD motivo, LPVOID lp) {
    (void)lp;
    if (motivo == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(dll);
        HANDLE h = CreateThread(NULL, 0, Iniciar, NULL, 0, NULL);
        if (h) CloseHandle(h);
    }
    return TRUE;
}

__declspec(dllexport) void InitMod(void) {}
__declspec(dllexport) HRESULT WINAPI DirectInput8Create(HINSTANCE h, DWORD v, REFIID r, LPVOID *o, LPUNKNOWN u) {
    (void)h; (void)v; (void)r; (void)o; (void)u;
    return 0x80004002L; /* E_NOINTERFACE */
}
