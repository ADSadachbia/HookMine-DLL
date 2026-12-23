#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <tlhelp32.h>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>

// Dishonored2.exe 1.77.9.0 (Steam) - RVAs adjusted by -0xC00 from Claude's 1.77.8-ish build
static const uintptr_t RVA_FILTRO   = 0x449B20;  // arkCpntStunMine sensor/filter
static const uintptr_t RVA_RESOLVE  = 0x7B5200;  // handle -> entity (delta-adjusted)
static const uintptr_t RVA_ORIGEN   = 0x877630;  // entity -> position float[3] (delta-adjusted)
static const uintptr_t RVA_TELEPORT = 0x87C5E0;  // teleport(pos, mat3, bool)
static const uintptr_t RVA_GLOBAL   = 0x39A4690; // game global ptr (delta-adjusted)

typedef void (*FiltroFn)(uint8_t *mine, uint8_t *lista);
typedef void *(*ResolveFn)(void *mgr, uint32_t *handle);
typedef void (*OrigenFn)(void *entidad, float *xyz);
typedef void (*TeleportFn)(void *entidad, const float *pos, const float *mat3, bool flag);

static uint8_t *g_base = nullptr;
static uint8_t *g_target = nullptr;
static char g_log[MAX_PATH] = {};
static char g_ini[MAX_PATH] = {};
static float g_distancia = 0.5f;
static DWORD g_duracion = 300;
static PVOID g_veh = nullptr;
static CRITICAL_SECTION g_cs;
static bool g_csInit = false;
static volatile LONG g_hits = 0;

struct Tiron {
    uint8_t *mine;
    uint32_t handle;
    float ini[3], fin[3];
    DWORD inicio;
    int pasos;
    bool activo;
};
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

static bool PtrOk(const void *p) {
    uintptr_t v = (uintptr_t)p;
    return v > 0x10000 && v < 0x0000800000000000ULL;
}

static void DisableDr0ThisThread() {
    CONTEXT ctx; memset(&ctx, 0, sizeof(ctx)); ctx.ContextFlags = CONTEXT_DEBUG_REGISTERS;
    HANDLE th = GetCurrentThread();
    if (GetThreadContext(th, &ctx)) {
        ctx.Dr0 = 0;
        ctx.Dr7 &= ~1ULL;
        SetThreadContext(th, &ctx);
    }
}
static void EnableDr0ThisThread() {
    CONTEXT ctx; memset(&ctx, 0, sizeof(ctx)); ctx.ContextFlags = CONTEXT_DEBUG_REGISTERS;
    HANDLE th = GetCurrentThread();
    if (GetThreadContext(th, &ctx)) {
        ctx.Dr0 = (DWORD64)g_target;
        ctx.Dr7 |= 1ULL;
        ctx.Dr7 &= ~(3ULL << 16);
        ctx.Dr7 &= ~(3ULL << 18);
        SetThreadContext(th, &ctx);
    }
}

static void *Entidad(uint32_t handle) {
    if (!g_base) return NULL;
    uint8_t *global = *(uint8_t **)(g_base + RVA_GLOBAL);
    if (!PtrOk(global)) return NULL;
    void *mgr = global + 0x3130B0;
    return ((ResolveFn)(g_base + RVA_RESOLVE))(mgr, &handle);
}

static bool LeerPos(void *ent, float out[3]) {
    if (!PtrOk(ent)) return false;
    out[0]=out[1]=out[2]=0;
    ((OrigenFn)(g_base + RVA_ORIGEN))(ent, out);
    if (!std::isfinite(out[0]) || !std::isfinite(out[1]) || !std::isfinite(out[2])) return false;
    if (fabsf(out[0]) > 500000.f || fabsf(out[1]) > 500000.f || fabsf(out[2]) > 500000.f) return false;
    return true;
}

static void Avanzar(Tiron &t) {
    void *ent = Entidad(t.handle);
    if (!ent) { t.activo = false; return; }
    DWORD pasado = GetTickCount() - t.inicio;
    float k = pasado >= g_duracion ? 1.0f : (float)pasado / (float)g_duracion;
    float k2 = k * k;
    float pos[3] = {
        t.ini[0] + (t.fin[0] - t.ini[0]) * k2,
        t.ini[1] + (t.fin[1] - t.ini[1]) * k2,
        t.ini[2] + (t.fin[2] - t.ini[2]) * k2
    };
    float axis[9];
    memcpy(axis, (uint8_t *)ent + 0x30C, sizeof(axis));
    ((TeleportFn)(g_base + RVA_TELEPORT))(ent, pos, axis, false);
    t.pasos++;
    if (k >= 1.0f) {
        Log("pull hecho: handle=%08X pasos=%d ms=%lu", t.handle, t.pasos, (unsigned long)pasado);
        t.activo = false;
    }
}

static void Empezar(uint8_t *mine, uint8_t *lista) {
    DWORD ahora = GetTickCount();
    Tiron *libre = nullptr;
    for (auto &t : g_pull) {
        if (t.activo && t.mine == mine && (ahora - t.inicio) < 2000) return;
        if (!t.activo && !libre) libre = &t;
    }
    if (!libre) return;

    uint8_t *datos = *(uint8_t **)lista;
    if (!PtrOk(datos)) return;
    uint32_t handle = *(uint32_t *)(datos);
    void *ent = Entidad(handle);
    if (!ent) { Log("pull: no ent para handle=%08X", handle); return; }

    uint8_t *mineObj = *(uint8_t **)(mine + 0x10);
    if (!PtrOk(mineObj)) return;
    float *mp = (float *)(mineObj + 0x300);
    float m[3] = { mp[0], mp[1], mp[2] };
    float p[3] = {0,0,0};
    if (!LeerPos(ent, p)) { Log("pull: no pos ent=%p", ent); return; }

    float dx = p[0] - m[0], dy = p[1] - m[1];
    float d = sqrtf(dx * dx + dy * dy);
    Log("pull candidate: d=%.2f mine=(%.2f %.2f %.2f) ent=(%.2f %.2f %.2f)", d, m[0],m[1],m[2], p[0],p[1],p[2]);
    if (d <= g_distancia || d > 25.0f) return;

    *libre = {};
    libre->mine = mine; libre->handle = handle;
    libre->ini[0]=p[0]; libre->ini[1]=p[1]; libre->ini[2]=p[2];
    libre->fin[0]=m[0] + dx / d * g_distancia;
    libre->fin[1]=m[1] + dy / d * g_distancia;
    libre->fin[2]=p[2];
    libre->inicio = ahora; libre->activo = true;
    Log("pull start: handle=%08X d=%.2f (%.2f %.2f %.2f) -> (%.2f %.2f %.2f)", handle, d, p[0],p[1],p[2], libre->fin[0],libre->fin[1],libre->fin[2]);
}

static void DoHookLogic(uint8_t *mine, uint8_t *lista) {
    if (!PtrOk(mine) || !PtrOk(lista)) return;
    if (!g_csInit) return;
    EnterCriticalSection(&g_cs);
    int state = *(int *)(mine + 0x2C);
    if (state == 2) {
        uint32_t n = *(uint32_t *)(lista + 8) & 0xFFFFFF;
        if (n) {
            LONG h = InterlockedIncrement(&g_hits);
            if (h < 50 || (h % 100) == 0) Log("hit #%ld state=2 targets=%u", (long)h, (unsigned)n);
            Empezar(mine, lista);
        }
    }
    for (auto &t : g_pull) { if (t.activo && t.mine == mine) Avanzar(t); }
    LeaveCriticalSection(&g_cs);
}

static void WINAPI HookStun(uint8_t *mine, uint8_t *lista) {
    DisableDr0ThisThread();
    ((FiltroFn)g_target)(mine, lista); // call original (possibly patched) in place
    EnableDr0ThisThread();
    DoHookLogic(mine, lista);
}

static LONG CALLBACK VehHandler(PEXCEPTION_POINTERS ep) {
    if (!ep || !ep->ExceptionRecord || !ep->ContextRecord) return EXCEPTION_CONTINUE_SEARCH;
    if (ep->ExceptionRecord->ExceptionCode != EXCEPTION_SINGLE_STEP) return EXCEPTION_CONTINUE_SEARCH;
    if ((uint8_t*)ep->ContextRecord->Rip != g_target) return EXCEPTION_CONTINUE_SEARCH;
    ep->ContextRecord->Rip = (DWORD64)&HookStun;
    ep->ContextRecord->Dr0 = (DWORD64)g_target;
    ep->ContextRecord->Dr7 |= 1ULL;
    ep->ContextRecord->Dr7 &= ~(3ULL << 16);
    ep->ContextRecord->Dr7 &= ~(3ULL << 18);
    return EXCEPTION_CONTINUE_EXECUTION;
}

static void SetHwBpAllThreads(uintptr_t addr) {
    DWORD pid = GetCurrentProcessId();
    DWORD selfTid = GetCurrentThreadId();
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    if (snap == INVALID_HANDLE_VALUE) return;
    THREADENTRY32 te; te.dwSize = sizeof(te);
    if (Thread32First(snap, &te)) {
        do {
            if (te.th32OwnerProcessID != pid) continue;
            HANDLE th = OpenThread(THREAD_GET_CONTEXT | THREAD_SET_CONTEXT | THREAD_SUSPEND_RESUME, FALSE, te.th32ThreadID);
            if (!th) continue;
            if (te.th32ThreadID != selfTid) SuspendThread(th);
            CONTEXT ctx; memset(&ctx, 0, sizeof(ctx)); ctx.ContextFlags = CONTEXT_DEBUG_REGISTERS;
            if (GetThreadContext(th, &ctx)) {
                ctx.Dr0 = (DWORD64)addr;
                ctx.Dr7 |= 1ULL;
                ctx.Dr7 &= ~(3ULL << 16);
                ctx.Dr7 &= ~(3ULL << 18);
                SetThreadContext(th, &ctx);
            }
            if (te.th32ThreadID != selfTid) ResumeThread(th);
            CloseHandle(th);
        } while (Thread32Next(snap, &te));
    }
    CloseHandle(snap);
}

static DWORD WINAPI Iniciar(LPVOID) {
    g_base = (uint8_t *)GetModuleHandleA(NULL);
    HMODULE self = NULL;
    GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCSTR)&Iniciar, &self);
    if (self) GetModuleFileNameA(self, g_log, MAX_PATH);
    else GetModuleFileNameA((HMODULE)g_base, g_log, MAX_PATH);
    char *punto = strrchr(g_log, '.'); if (punto) strcpy(punto, ".log");
    strcpy(g_ini, g_log);
    char *ext = strrchr(g_ini, '.'); if (ext) strcpy(ext, ".ini");
    g_distancia = GetPrivateProfileIntA("HookMine", "DistanciaCm", 50, g_ini) / 100.0f;
    g_duracion  = GetPrivateProfileIntA("HookMine", "DuracionMs", 300, g_ini);

    g_target = g_base + RVA_FILTRO;
    Log("=== HookMine (pull v3-hwbp) init base=%p dist=%.2fm dur=%lums ===", g_base, (double)g_distancia, (unsigned long)g_duracion);
    Log("RVAs: filtro=%p resolve=%p origen=%p teleport=%p global=%p", (void*)RVA_FILTRO,(void*)RVA_RESOLVE,(void*)RVA_ORIGEN,(void*)RVA_TELEPORT,(void*)RVA_GLOBAL);
    Log("Target bytes: %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X", g_target[0],g_target[1],g_target[2],g_target[3],g_target[4],g_target[5],g_target[6],g_target[7],g_target[8],g_target[9],g_target[10],g_target[11],g_target[12],g_target[13]);

    g_veh = AddVectoredExceptionHandler(1, VehHandler);
    if (!g_veh) { Log("AddVectoredExceptionHandler fallo"); return 0; }
    SetHwBpAllThreads((uintptr_t)g_target);
    Log("HWBP instalado en %p. HookMine activo (sin parche de bytes).", g_target);

    for (;;) { Sleep(10000); SetHwBpAllThreads((uintptr_t)g_target); }
    return 0;
}

BOOL WINAPI DllMain(HINSTANCE dll, DWORD motivo, LPVOID) {
    if (motivo == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(dll);
        InitializeCriticalSection(&g_cs);
        g_csInit = true;
        HANDLE h = CreateThread(NULL, 0, Iniciar, NULL, 0, NULL);
        if (h) CloseHandle(h);
    }
    return TRUE;
}

extern "C" __declspec(dllexport) void InitMod() {}
extern "C" __declspec(dllexport) HRESULT WINAPI DirectInput8Create(HINSTANCE, DWORD, void*, void**, void*) { return 0x80004002L; }