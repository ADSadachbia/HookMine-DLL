#include <windows.h>
#include <cstdint>
#include <cstdio>
#include <cstdarg>
#include <cstring>

static const uintptr_t RVA_FILTRO  = 0x44A720;   // arkCpntStunMine: filters targets
static const uintptr_t RVA_RESOLVE = 0x7B5E00;   // handle -> entidad
static const uintptr_t RVA_ORIGEN  = 0x878230;   // entidad -> posicion
static const uintptr_t RVA_GLOBAL  = 0x39A5290;  // puntero global del juego
static const size_t    ROBADOS     = 14;         // instrucciones completas, sin rip

typedef void  (*FiltroFn)(uint8_t *mine, uint8_t *lista);
typedef void *(*ResolveFn)(void *mgr, uint32_t *handle);
typedef void  (*OrigenFn)(void *entidad, float *xyz);

static uint8_t *g_base;
static FiltroFn g_original;
static char g_log[MAX_PATH];
static DWORD g_ultimo;

static void Log(const char *fmt, ...)
{
    FILE *f = fopen(g_log, "a");
    if (!f) return;
    va_list a; va_start(a, fmt);
    vfprintf(f, fmt, a);
    va_end(a);
    fputc('\n', f);
    fclose(f);
}

static void HookFiltro(uint8_t *mine, uint8_t *lista)
{
    g_original(mine, lista);   // deja en la lista solo los targets validos

    uint32_t n = *(uint32_t *)(lista + 8) & 0xFFFFFF;
    if (!n || GetTickCount() - g_ultimo < 500) return;
    g_ultimo = GetTickCount();

    float *m = (float *)(*(uint8_t **)(mine + 0x10) + 0x300);
    Log("mine=%p pos=(%.2f %.2f %.2f) targets=%u", mine, m[0], m[1], m[2], n);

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

static void SaltoAbsoluto(uint8_t *en, const void *destino)
{
    const uint8_t jmp[6] = {0xFF, 0x25, 0, 0, 0, 0};
    memcpy(en, jmp, 6);
    memcpy(en + 6, &destino, 8);
}

static DWORD WINAPI Iniciar(LPVOID)
{
    // mov rax,rsp; mov [rax+8],rcx; push rbp,rsi,rdi,r12,r13
    static const uint8_t firma[ROBADOS] =
        {0x48,0x8B,0xC4,0x48,0x89,0x48,0x08,0x55,0x56,0x57,0x41,0x54,0x41,0x55};

    g_base = (uint8_t *)GetModuleHandleA(NULL);
    uint8_t *destino = g_base + RVA_FILTRO;
    if (memcmp(destino, firma, ROBADOS) != 0) {
        Log("La firma no coincide (otra version u otro hook). No se hace nada.");
        return 0;
    }
    uint8_t *tramp = (uint8_t *)VirtualAlloc(NULL, 64, MEM_COMMIT | MEM_RESERVE,
                                             PAGE_EXECUTE_READWRITE);
    if (!tramp) return 0;
    memcpy(tramp, destino, ROBADOS);
    SaltoAbsoluto(tramp + ROBADOS, destino + ROBADOS);
    g_original = (FiltroFn)tramp;

    DWORD prot;
    if (!VirtualProtect(destino, ROBADOS, PAGE_EXECUTE_READWRITE, &prot)) return 0;
    SaltoAbsoluto(destino, (const void *)&HookFiltro);
    VirtualProtect(destino, ROBADOS, prot, &prot);
    FlushInstructionCache(GetCurrentProcess(), destino, ROBADOS);
    Log("Hook instalado.");
    return 0;
}

BOOL WINAPI DllMain(HINSTANCE dll, DWORD motivo, LPVOID)
{
    if (motivo == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(dll);
        GetModuleFileNameA(dll, g_log, MAX_PATH);
        char *punto = strrchr(g_log, '.');
        if (punto && punto + 5 <= g_log + MAX_PATH) strcpy(punto, ".log");
        HANDLE h = CreateThread(NULL, 0, Iniciar, NULL, 0, NULL);
        if (h) CloseHandle(h);
    }
    return TRUE;
}
