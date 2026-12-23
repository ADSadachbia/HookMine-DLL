#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>

// Dishonored2.exe 1.77.9.0 (Steam) - RVAs verified against the PE (.text: RVA = file offset + 0xC00)
// Do NOT subtract 0xC00 from these RVAs: that lands mid-instruction and crashes when the mine is used.
static const uintptr_t RVA_FILTRO   = 0x44A720;  // arkCpntStunMine sensor/filter (builds victim list + arc)
static const uintptr_t RVA_RESOLVE  = 0x7B5E00;  // handle -> entity
static const uintptr_t RVA_ORIGEN   = 0x878230;  // entity -> position float[3]
static const uintptr_t RVA_TELEPORT = 0x87D1E0;  // teleport(pos, mat3, bool)
static const uintptr_t RVA_GLOBAL   = 0x39A5290; // game global ptr

typedef void (*FiltroFn)(uint8_t *mine, uint8_t *lista);
typedef void *(*ResolveFn)(void *mgr, uint32_t *handle);
typedef void (*OrigenFn)(void *entidad, float *xyz);
typedef void (*TeleportFn)(void *entidad, const float *pos, const float *mat3, bool flag);

static uint8_t *g_base = nullptr;
static FiltroFn g_stun = nullptr;
static char g_log[MAX_PATH] = {};
static char g_ini[MAX_PATH] = {};
static float g_distancia = 0.35f;  // final distance to mine center
static float g_radio = 25.0f;     // max detection range
static DWORD g_duracion = 250;    // initial pull duration
static DWORD g_holdMs = 0;        // 0 = hold while mine stays alive
static CRITICAL_SECTION g_cs;
static bool g_csInit = false;
static volatile LONG g_hits = 0;
static volatile LONG g_enHook = 0;

struct Tiron {
    uint8_t *mine;
    uint32_t handle;
    float ini[3], fin[3];
    DWORD inicio, visto, ultimoTick;
    int pasos, teles;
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

static void *Entidad(uint32_t handle) {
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

static bool PosMina(uint8_t *mine, float out[3]) {
    if (!PtrOk(mine)) return false;
    uint8_t *mineObj = *(uint8_t **)(mine + 0x10);
    if (!PtrOk(mineObj)) return false;
    float *mp = (float *)(mineObj + 0x300);
    if (!std::isfinite(mp[0]) || !std::isfinite(mp[1]) || !std::isfinite(mp[2])) return false;
    out[0]=mp[0]; out[1]=mp[1]; out[2]=mp[2];
    return true;
}

static float g_velocidad = 7.0f;  // m/s del arrastre (suaviza el "teleport")

static void Avanzar(Tiron &t) {
    void *ent = Entidad(t.handle);
    if (!ent) { Log("pull release (null entity): handle=%08X", t.handle); t.activo = false; return; }
    DWORD ahora = GetTickCount();
    DWORD pasado = ahora - t.inicio;
    DWORD dt = ahora - t.ultimoTick;
    if (dt > 100) dt = 100; // clamp por hitches/cargas
    if (dt == 0) dt = 16;
    t.ultimoTick = ahora;

    float m[3];
    if (!PosMina(t.mine, m)) { Log("pull release (mine has no position): handle=%08X", t.handle); t.activo = false; return; }
    float dx0 = t.ini[0] - m[0], dy0 = t.ini[1] - m[1];
    float d0 = sqrtf(dx0 * dx0 + dy0 * dy0);
    if (d0 > 0.001f) {
        m[0] += dx0 / d0 * g_distancia;
        m[1] += dy0 / d0 * g_distancia;
    }
    m[2] = t.ini[2];

    float actual[3];
    if (!LeerPos(ent, actual)) return;

    float dx = m[0] - actual[0], dy = m[1] - actual[1], dz = m[2] - actual[2];
    float dist = sqrtf(dx*dx + dy*dy + dz*dz);

    // Movimiento suave: paso maximo por tick segun velocidad configurada.
    float pasoMax = g_velocidad * (dt / 1000.0f);
    if (pasoMax < 0.01f) pasoMax = 0.01f;
    bool llego = dist <= pasoMax;
    float pos[3];
    if (llego) {
        pos[0]=m[0]; pos[1]=m[1]; pos[2]=m[2];
    } else {
        pos[0] = actual[0] + dx / dist * pasoMax;
        pos[1] = actual[1] + dy / dist * pasoMax;
        pos[2] = actual[2] + dz / dist * pasoMax;
    }

    // En hold, solo corregir si se aleja; durante el pull siempre mover.
    bool mandar = !llego;
    if (llego) {
        float ex = actual[0] - m[0], ey = actual[1] - m[1], ez = actual[2] - m[2];
        if (sqrtf(ex*ex + ey*ey + ez*ez) > 0.12f) mandar = true;
    }

    t.pasos++;
    if (mandar) {
        float axis[9];
        memcpy(axis, (uint8_t *)ent + 0x30C, sizeof(axis));
        ((TeleportFn)(g_base + RVA_TELEPORT))(ent, pos, axis, false);
        t.teles++;
        if (t.teles == 1) {
            Log("pull start: handle=%08X dist=%.2f vel=%.1fm/s -> (%.2f %.2f %.2f)", t.handle,
                (double)dist, (double)g_velocidad, m[0], m[1], m[2]);
        } else if (llego && (t.teles % 20) == 0) {
            Log("pull HOLD: handle=%08X ms=%lu teles=%d pos=(%.2f %.2f %.2f)",
                t.handle, (unsigned long)pasado, t.teles, pos[0], pos[1], pos[2]);
        }
    }
    if (g_holdMs && pasado > g_holdMs) {
        Log("pull release (HoldMs): handle=%08X ms=%lu", t.handle, (unsigned long)pasado);
        t.activo = false;
    }
}

static bool YaAgarrado(uint32_t handle) {
    for (auto &t : g_pull) if (t.activo && t.handle == handle) return true;
    return false;
}

static uint32_t ElegirObjetivo(uint8_t *mine, uint8_t *lista, uint8_t entryOut[0x40]) {
    float m[3];
    if (!PosMina(mine, m)) return 0;
    uint8_t *datos = *(uint8_t **)lista;
    uint32_t total = (*(uint32_t *)(lista + 8)) & 0xFFFFFF;
    if (!PtrOk(datos) || total > 256) return 0;

    uint32_t mejorHandle = 0;
    float mejorD = g_radio;
    for (uint32_t i = 0; i < total; i++) {
        uint8_t *e = datos + (size_t)i * 0x40;
        uint32_t handle = *(uint32_t *)e;
        if (handle == 1 || (handle & 0xFFFF0000) == 0) continue; // jugador / handles especiales
        if (YaAgarrado(handle)) continue;
        void *ent = Entidad(handle);
        if (!ent) continue;
        float p[3];
        if (!LeerPos(ent, p)) continue;
        float dx = p[0] - m[0], dy = p[1] - m[1];
        float d = sqrtf(dx * dx + dy * dy);
        if (d > g_distancia && d < mejorD) {
            mejorD = d; mejorHandle = handle;
            memcpy(entryOut, e, 0x40);
        }
    }
    return mejorHandle;
}

static void HookStun(uint8_t *mine, uint8_t *lista) {
    if (InterlockedExchange(&g_enHook, 1) != 0) { g_stun(mine, lista); InterlockedExchange(&g_enHook, 0); return; }
    if (!PtrOk(mine) || !PtrOk(lista) || !g_csInit) {
        g_stun(mine, lista); InterlockedExchange(&g_enHook, 0); return;
    }

    EnterCriticalSection(&g_cs);
    DWORD ahora = GetTickCount();
    int state = *(int *)(mine + 0x2C);

    // Trim the list to ONE single target before calling the original filter:
    // so the game marks only 1 victim in [mine+0x1e0] and applies its native stun
    // to that single NPC, without stunning everyone in radius.
    uint8_t entry[0x40] = {};
    uint32_t elegido = ElegirObjetivo(mine, lista, entry);
    uint32_t *cnt = (uint32_t *)(lista + 8);
    uint32_t cntOrig = *cnt;
    uint32_t tag = cntOrig & 0xFF000000;

    if (elegido) {
        struct { uint8_t *items; uint32_t cnt; uint32_t pad; } local = { entry, 1 | tag, 0 };
        g_stun(mine, (uint8_t *)&local);
        uint32_t sobrevivientes = local.cnt & 0xFFFFFF;
        if (sobrevivientes && *(uint32_t *)entry == elegido) {
            // Null the arc/electricity: end point = mine position (zero length, invisible)
            float mp[3];
            if (PosMina(mine, mp)) memcpy(entry + 0x20, mp, 12);
            else memset(entry + 0x20, 0, 12);
            *(uint32_t *)(entry + 0x2C) = 0;
            uint8_t *datos = *(uint8_t **)lista;
            memcpy(datos, entry, 0x40);
            *cnt = tag | 1;
            LONG h = InterlockedIncrement(&g_hits);
            if (h < 30 || (h % 100) == 0)
                Log("filter 1 target: hit #%ld state=%d orig=%u handle=%08X",
                    (long)h, state, cntOrig & 0xFFFFFF, elegido);
        } else {
            *cnt = cntOrig; // el filtro rechazo al candidato; no tocar nada
            Log("filter rejected candidate handle=%08X state=%d", elegido, state);
        }
    } else {
        g_stun(mine, lista);
    }

    for (auto &t : g_pull) {
        if (!t.activo) continue;
        if (t.mine == mine) {
            t.visto = ahora;
        } else if ((ahora - t.visto) > 3000) {
            Log("pull release (mine absent): handle=%08X", t.handle);
            t.activo = false;
        }
    }
    for (auto &t : g_pull) { if (t.activo) Avanzar(t); }

    bool yaAgarrada = false;
    for (auto &t : g_pull) if (t.activo && t.mine == mine) yaAgarrada = true;
    if (elegido && !yaAgarrada) {
        Tiron *libre = nullptr;
        for (auto &t : g_pull) if (!t.activo && !libre) libre = &t;
        if (libre) {
            void *ent = Entidad(elegido);
            float p[3], m[3];
            if (ent && LeerPos(ent, p) && PosMina(mine, m)) {
                *libre = {};
                libre->mine = mine; libre->handle = elegido;
                libre->ini[0]=p[0]; libre->ini[1]=p[1]; libre->ini[2]=p[2];
                libre->fin[0]=m[0]; libre->fin[1]=m[1]; libre->fin[2]=p[2];
                libre->inicio = ahora; libre->visto = ahora; libre->ultimoTick = ahora; libre->activo = true;
                Log("grab assigned: handle=%08X state=%d", elegido, state);
            }
        }
    }
    LeaveCriticalSection(&g_cs);
    InterlockedExchange(&g_enHook, 0);
}

static void SaltoAbsoluto(uint8_t *en, const void *destino) {
    const uint8_t jmp[6] = {0xFF, 0x25, 0, 0, 0, 0};
    memcpy(en, jmp, 6);
    memcpy(en + 6, &destino, 8);
}

static bool InstalarHook(const char *nombre, uintptr_t rva, const uint8_t *firma, size_t n, void *hookFn, void **outOriginal) {
    uint8_t *destino = g_base + rva;
    DWORD prot0;
    if (!VirtualProtect(destino, n, PAGE_EXECUTE_READWRITE, &prot0)) { Log("%s: VirtualProtect fallo", nombre); return false; }

    if (destino[0] == 0xFF && destino[1] == 0x25 && destino[2] == 0x00 && destino[3] == 0x00 && destino[4] == 0x00 && destino[5] == 0x00) {
        void *prev = nullptr;
        memcpy(&prev, destino + 6, 8);
        Log("%s: already hooked (abs jmp) at %p, chaining. prev=%p", nombre, destino, prev);
        void *newFn = hookFn;
        memcpy(destino + 6, &newFn, 8);
        VirtualProtect(destino, n, prot0, &prot0);
        FlushInstructionCache(GetCurrentProcess(), destino, n);
        *outOriginal = prev;
        return true;
    }

    bool firmaOk = (memcmp(destino, firma, n) == 0);
    Log("%s: signatureOk=%d at %p", nombre, (int)firmaOk, destino);
    Log("  expected: %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X",
        firma[0],firma[1],firma[2],firma[3],firma[4],firma[5],firma[6],firma[7],firma[8],firma[9],firma[10],firma[11],firma[12],firma[13]);
    Log("  actual:   %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X",
        destino[0],destino[1],destino[2],destino[3],destino[4],destino[5],destino[6],destino[7],destino[8],destino[9],destino[10],destino[11],destino[12],destino[13]);

    uint8_t *tramp = (uint8_t *)VirtualAlloc(NULL, 64, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    if (!tramp) { Log("%s: VirtualAlloc fallo", nombre); VirtualProtect(destino, n, prot0, &prot0); return false; }
    memcpy(tramp, destino, n);
    SaltoAbsoluto(tramp + n, destino + n);
    SaltoAbsoluto(destino, hookFn);
    VirtualProtect(destino, n, prot0, &prot0);
    FlushInstructionCache(GetCurrentProcess(), destino, n);
    *outOriginal = tramp;
    Log("%s: hook installed at %p trampoline=%p", nombre, destino, tramp);
    return true;
}

static DWORD WINAPI Iniciar(LPVOID) {
    static const uint8_t fFiltro[14] = {0x48,0x8B,0xC4,0x48,0x89,0x48,0x08,0x55,0x56,0x57,0x41,0x54,0x41,0x55};

    Sleep(3000);
    g_base = (uint8_t *)GetModuleHandleA(NULL);
    HMODULE self = NULL;
    GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCSTR)&Iniciar, &self);
    if (self) GetModuleFileNameA(self, g_log, MAX_PATH);
    else GetModuleFileNameA((HMODULE)g_base, g_log, MAX_PATH);
    char *punto = strrchr(g_log, '.'); if (punto) strcpy(punto, ".log");
    strcpy(g_ini, g_log);
    char *ext = strrchr(g_ini, '.'); if (ext) strcpy(ext, ".ini");
    g_distancia = GetPrivateProfileIntA("HookMine", "DistanciaCm", 35, g_ini) / 100.0f;
    g_radio     = GetPrivateProfileIntA("HookMine", "RadioCm", 2500, g_ini) / 100.0f;
    g_duracion  = GetPrivateProfileIntA("HookMine", "DuracionMs", 250, g_ini);
    g_holdMs    = GetPrivateProfileIntA("HookMine", "HoldMs", 0, g_ini);
    g_velocidad = GetPrivateProfileIntA("HookMine", "VelocidadMps", 7, g_ini) * 1.0f;

    Log("=== HookMine (pull v12-smooth) init base=%p dist=%.2fm radio=%.1fm vel=%.1fm/s hold=%lums ===",
        g_base, (double)g_distancia, (double)g_radio, (double)g_velocidad, (unsigned long)g_holdMs);
    Log("RVAs: filtro=%p resolve=%p origen=%p teleport=%p global=%p", (void*)RVA_FILTRO,(void*)RVA_RESOLVE,(void*)RVA_ORIGEN,(void*)RVA_TELEPORT,(void*)RVA_GLOBAL);

    void *orig = nullptr;
    if (InstalarHook("STUN", RVA_FILTRO, fFiltro, sizeof(fFiltro), (void*)&HookStun, &orig)) {
        g_stun = (FiltroFn)orig;
        Log("HookMine active (native stun on 1 target, no arc).");
    } else {
        Log("Could not hook STUN.");
    }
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


