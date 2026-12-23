#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cstdint>
#include <cstdio>
#include <cstdarg>
#include <cstring>

// Dishonored2.exe 1.77.9.0 (Steam) - signature-verified hook point
static const uintptr_t RVA_FILTRO  = 0x449B20;   // arkCpntStunMine filter/sensor (verified)
static const uintptr_t RVA_RESOLVE = 0x7B5200;   // handle -> entidad (delta-adjusted, VERIFY IN LOG)
static const uintptr_t RVA_ORIGEN  = 0x877630;   // entidad -> posicion (delta-adjusted, VERIFY IN LOG)
static const uintptr_t RVA_GLOBAL  = 0x39A4690;  // puntero global (delta-adjusted)
static const size_t    ROBADOS     = 14;

typedef void  (*FiltroFn)(uint8_t *mine, uint8_t *lista);
typedef void *(*ResolveFn)(void *mgr, uint32_t *handle);
typedef void  (*OrigenFn)(void *entidad, float *xyz);

static uint8_t *g_base;
static FiltroFn g_original;
static char g_log[MAX_PATH];
static DWORD g_ultimo;

static void Log(const char *fmt, ...) {
    FILE *f = fopen(g_log, "a");
    if (!f) return;
    SYSTEMTIME st; GetLocalTime(&st);
    fprintf(f, "[%02u:%02u:%02u.%03u] ", st.wHour, st.wMinute, st.wSecond, st.wMilliseconds);
    va_list a; va_start(a, fmt); vfprintf(f, fmt, a); va_end(a);
    fputc('\n', f); fclose(f);
}

static void HookFiltro(uint8_t *mine, uint8_t *lista) {
    g_original(mine, lista);
    uint32_t n = *(uint32_t *)(lista + 8) & 0xFFFFFF;
    if (!n || GetTickCount() - g_ultimo < 500) return;
    g_ultimo = GetTickCount();
    float *m = (float *)(*(uint8_t **)(mine + 0x10) + 0x300);
    Log("mine=%p pos=(%.2f %.2f %.2f) targets=%u state=%d", mine, m[0], m[1], m[2], n, *(int*)(mine+0x2C));
    uint8_t *datos = *(uint8_t **)lista;
    void *mgr = *(uint8_t **)(g_base + RVA_GLOBAL) + 0x3130B0;
    for (uint32_t i = 0; i < n && i < 8; i++) {
        uint32_t handle = *(uint32_t *)(datos + i * 0x40);
        void *ent = ((ResolveFn)(g_base + RVA_RESOLVE))(mgr, &handle);
        if (!ent) continue;
        float p[3] = {0, 0, 0};
        ((OrigenFn)(g_base + RVA_ORIGEN))(ent, p);
        Log("  handle=%08X entidad=%p pos=(%.2f %.2f %.2f)", handle, ent, p[0], p[1], p[2]);
    }
}

static void SaltoAbsoluto(uint8_t *en, const void *destino) {
    const uint8_t jmp[6] = {0xFF, 0x25, 0, 0, 0, 0};
    memcpy(en, jmp, 6);
    memcpy(en + 6, &destino, 8);
}

static DWORD WINAPI Iniciar(LPVOID) {
    static const uint8_t firma[ROBADOS] = {0x48,0x8B,0xC4,0x48,0x89,0x48,0x08,0x55,0x56,0x57,0x41,0x54,0x41,0x55};
    g_base = (uint8_t *)GetModuleHandleA(NULL);
    HMODULE self = NULL;
    GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,(LPCSTR)&Iniciar,&self);
    if (self) GetModuleFileNameA(self, g_log, MAX_PATH); else GetModuleFileNameA((HMODULE)g_base, g_log, MAX_PATH);
    char *punto = strrchr(g_log, '.'); if (punto) strcpy(punto, ".log");
    Log("=== HookMine stage1(log-only) init base=%p ===", g_base);
    Log("RVAs filtro=%p resolve=%p origen=%p global=%p", (void*)RVA_FILTRO,(void*)RVA_RESOLVE,(void*)RVA_ORIGEN,(void*)RVA_GLOBAL);
    uint8_t *destino = g_base + RVA_FILTRO;
    if (memcmp(destino, firma, ROBADOS) != 0) {
        Log("Signature mismatch. Not hooking.");
        Log("actual: %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X", destino[0],destino[1],destino[2],destino[3],destino[4],destino[5],destino[6],destino[7],destino[8],destino[9],destino[10],destino[11],destino[12],destino[13]);
        return 0;
    }
    uint8_t *tramp = (uint8_t *)VirtualAlloc(NULL, 64, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    if (!tramp) return 0;
    memcpy(tramp, destino, ROBADOS);
    SaltoAbsoluto(tramp + ROBADOS, destino + ROBADOS);
    g_original = (FiltroFn)tramp;
    DWORD prot;
    if (!VirtualProtect(destino, ROBADOS, PAGE_EXECUTE_READWRITE, &prot)) return 0;
    SaltoAbsoluto(destino, (const void *)&HookFiltro);
    VirtualProtect(destino, ROBADOS, prot, &prot);
    FlushInstructionCache(GetCurrentProcess(), destino, ROBADOS);
    Log("Hook instalado (log-only). Dispara una stun mine cerca de un NPC.");
    return 0;
}

BOOL WINAPI DllMain(HINSTANCE dll, DWORD motivo, LPVOID) {
    if (motivo == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(dll);
        HANDLE h = CreateThread(NULL, 0, Iniciar, NULL, 0, NULL);
        if (h) CloseHandle(h);
    }
    return TRUE;
}
extern "C" __declspec(dllexport) void InitMod() {}
extern "C" __declspec(dllexport) HRESULT WINAPI DirectInput8Create(HINSTANCE, DWORD, void*, void**, void*) { return 0x80004002L; }
