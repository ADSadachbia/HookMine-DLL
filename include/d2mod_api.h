#pragma once

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <cstddef>
#include <cstdint>

#define D2MOD_API_VERSION 2u

enum D2ModPatchResult : uint32_t {
    D2MOD_PATCH_INVALID = 0,
    D2MOD_PATCH_APPLIED = 1,
    D2MOD_PATCH_SHARED = 2,
    D2MOD_PATCH_UPDATED = 3,
    D2MOD_PATCH_CONFLICT_LOST = 4,
    D2MOD_PATCH_EXPECTED_MISMATCH = 5,
    D2MOD_PATCH_OVERLAP_CONFLICT = 6
};

struct D2ModPatchRequest {
    uint32_t structSize;
    const char* patchId;       // Stable semantic ID, e.g. d2.bonecharm.learning-gate
    const char* sourceId;      // Plugin/mod ID requesting the patch
    const char* description;   // Human-readable description for logs
    void* address;
    const void* expectedBytes; // Optional expected vanilla/original bytes
    size_t expectedSize;       // Usually equal to replacementSize
    const void* replacementBytes;
    size_t replacementSize;
};

enum D2ModHookInstallResult : uint32_t {
    D2MOD_HOOK_INVALID = 0,
    D2MOD_HOOK_INSTALLED = 1,
    D2MOD_HOOK_EXISTING_ADAPTER = 2,
    D2MOD_HOOK_CONFLICT = 3,
    D2MOD_HOOK_FAILED = 4
};

enum D2ModHookPhase : uint32_t {
    D2MOD_HOOK_BEFORE = 0,
    D2MOD_HOOK_AFTER = 1
};

struct D2ModHookAdapterRequest {
    uint32_t structSize;
    const char* hookId;        // Stable hook contract ID
    const char* sourceId;
    const char* description;
    void* target;              // nullptr may be used to query/reuse an existing hookId
    void* adapterDetour;       // Typed adapter owned by the first participant
    const void* expectedBytes; // Optional original prologue validation
    size_t expectedSize;
    size_t stolenSize;         // >= 14; instructions must be trampoline-safe
};

using D2ModHookCallback = void (*)(void* context, void* userData);

struct D2ModHookCallbackRequest {
    uint32_t structSize;
    const char* hookId;
    const char* callbackId;    // Stable callback ID; duplicate IDs are shared/deduped
    const char* sourceId;
    D2ModHookPhase phase;
    int32_t priority;          // Lower runs earlier. Equal priority follows plugin/load order.
    D2ModHookCallback callback;
    void* userData;
};

enum D2ModHookCallbackResult : uint32_t {
    D2MOD_CALLBACK_INVALID = 0,
    D2MOD_CALLBACK_REGISTERED = 1,
    D2MOD_CALLBACK_SHARED = 2,
    D2MOD_CALLBACK_CONFLICT = 3
};

struct D2ModAPI {
    uint32_t structSize;
    uint32_t apiVersion;
    HMODULE gameModule;
    const wchar_t* gameDirectory;

    void (*Log)(const char* source, const char* message);
    void* (*FindPatternUnique)(const char* pattern);

    // Low-level write retained for advanced/unmanaged cases. Prefer RequestPatch.
    bool (*WriteMemory)(void* destination, const void* bytes, size_t size);

    // Central patch registry. Handles sharing, exact-region conflicts and saved winners.
    D2ModPatchResult (*RequestPatch)(const D2ModPatchRequest* request);

    // Managed hook broker. The first participant installs one physical detour/adapter.
    // Later participants reuse the same hook contract and register callbacks.
    D2ModHookInstallResult (*InstallHookAdapter)(const D2ModHookAdapterRequest* request, void** outTrampoline);
    D2ModHookCallbackResult (*RegisterHookCallback)(const D2ModHookCallbackRequest* request);
    void (*DispatchHookCallbacks)(const char* hookId, D2ModHookPhase phase, void* context);

    // Process-lifetime shared registry for cooperating plugins/services.
    uint64_t (*GetSharedFlags)(const char* key);
    uint64_t (*OrSharedFlags)(const char* key, uint64_t flags);
    bool (*ClaimService)(const char* key);

    // Manifest-driven plugin settings stored in Dishonored2Mods.json.
    bool (*GetSettingBool)(const char* sourceId, const char* key, bool defaultValue);
    int32_t (*GetSettingInt)(const char* sourceId, const char* key, int32_t defaultValue);
    const char* (*GetSettingString)(const char* sourceId, const char* key, const char* defaultValue);
};

using D2ModGetAPIVersionFn = uint32_t (*)();
using D2ModInitFn = bool (*)(const D2ModAPI* api);

// Native plugin exports:
// extern "C" __declspec(dllexport) uint32_t D2Mod_GetAPIVersion();
// extern "C" __declspec(dllexport) bool D2Mod_Init(const D2ModAPI* api);
