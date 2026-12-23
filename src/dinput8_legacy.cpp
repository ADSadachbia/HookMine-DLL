#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cstdio>

// Punto de entrada estándar para DLL en C++
BOOL APIENTRY DllMain(HMODULE hModule, DWORD ul_reason_for_call, LPVOID lpReserved) {
    switch (ul_reason_for_call) {
    case DLL_PROCESS_ATTACH:
        // Mensaje de prueba o inicialización del mod
        OutputDebugStringA("[Dishonored 2 Hookmine Mod] Loaded successfully!\n");
        // Aquí podemos inicializar hooks o logs
        break;
    case DLL_PROCESS_DETACH:
        break;
    }
    return TRUE;
}

// Exportación opcional para compatibilidad con el loader de Dishonored 2
extern "C" __declspec(dllexport) void InitMod() {
    MessageBoxA(NULL, "Dishonored 2 Hookmine Mod Initialized!", "Void Engine Mod", MB_OK);
}