#include "../include/d2mod_api.h"
#include <cstdio>
#include <cstring>

// HookMine (Dishonored 2) - D2 Mod Loader plugin skeleton
//
// Goal (option 2): reimplement/bridge the hookmine mechanic from
// Dishonored: Death of the Outsider into Dishonored 2.
//
// Reality check (important):
// - DOTO contains hookmine assets + gameplay decls (cpnthookmine,
//   cpnthookmineequipment, cpnthookminethrowable, cpntaihookreaction,
//   hookmine midnight scenes / active ragdolls, entitydefs, inventory items).
// - Dishonored 2's base game has NO hookmine entries in its .index files and
//   its executable does not expose the DOTO hookmine component types.
//   That means a data-only port cannot run the drag mechanic in DH2.
// - This plugin is the place to reimplement the behaviour at runtime by
//   hooking DH2 game functions (spawn/attach/AI reaction/animation).
//
// DOTO decls of interest (confirmed present in DOTO .index):
//   generated/decls/cpnthookmine/components/equipment/gadgets/hook_mine.cpnthookmine.decl
//   generated/decls/cpnthookmineequipment/components/characters/player/base/weapons/hook_mine.cpnthookmineequipment.decl
//   generated/decls/cpnthookminethrowable/components/equipment/gadgets/hook_mine_physics.cpnthookminethrowable.decl
//   generated/decls/cpntaihookreaction/components/characters/npc/base/aihookreaction_npc.cpntaihookreaction.decl
//   generated/decls/entitydef/models/weapons/gadgets/hook_mine_equipment.def.decl
//   generated/decls/entitydef/models/weapons/dlc01/gadgets/hook_mine_sphere.def.decl
//   generated/decls/inventoryitem/components/equipment/gadgets/hook_mine.inventoryitem.decl
//   generated/decls/midnightscene/midnight/gameplay/dlc01/player/base/gadgets/hookmine_equip.midnightscene.decl
//   generated/decls/midnightscene/midnight/gameplay/dlc01/player/base/gadgets/hookmine_unequip.midnightscene.decl
//   ... plus drag/grab midnight scenes and ar_hookmine_* activeragdolls per body part.

static const char* kId = "mio.hookmine";
static const D2ModAPI* gApi = nullptr;

static void Log(const char* msg) {
    if (gApi && gApi->Log) gApi->Log(kId, msg);
    else OutputDebugStringA(msg);
}

static void Logf(const char* fmt, ...) {
    char buf[1024] = {};
    va_list args;
    va_start(args, fmt);
    vsnprintf(buf, sizeof(buf), fmt, args);
    va_end(args);
    Log(buf);
}

// ---- planned hook points (stubs) ------------------------------------------
// These are the places the mechanic needs to be wired. Actual signatures/targets
// must be confirmed against Dishonored2.exe (x64) before installing adapters.
//
// 1) Gadget equip/use: intercept the equipment switch / throwable deploy to
//    recognise a "hookmine" item (or a replacement slot) and spawn our entity.
// 2) Projectile/placement: when the hookmine lands on a valid surface, arm it.
// 3) Trigger/proximity: detect NPC entering hookmine cone/radius.
// 4) Grab+drag: attach NPC to mine, play hookmine grab midnight scene / ragdoll
//    (ar_hookmine_*), pull toward surface, apply stun/damage state.
// 5) Salvage/pickup: allow reclaim like DOTO.
//
// For now we only register intent and log settings so the mod is safe to load.

static bool gEnabled = true;
static bool gDebug = false;
static int gPullForce = 100; // placeholder tuning knob

extern "C" __declspec(dllexport) uint32_t D2Mod_GetAPIVersion() {
    return D2MOD_API_VERSION;
}

extern "C" __declspec(dllexport) bool D2Mod_Init(const D2ModAPI* api) {
    if (!api || api->apiVersion != D2MOD_API_VERSION) return false;
    gApi = api;

    gEnabled = api->GetSettingBool(kId, "enabled", true);
    gDebug = api->GetSettingBool(kId, "debugLog", false);
    gPullForce = api->GetSettingInt(kId, "pullForce", 100);

    Log("HookMine plugin (skeleton) loaded.");
    Logf("settings: enabled=%s debugLog=%s pullForce=%d",
         gEnabled ? "true" : "false",
         gDebug ? "true" : "false",
         gPullForce);

    if (!gEnabled) {
        Log("Disabled by user setting; no hooks installed.");
        return true;
    }

    // TODO (RE required):
    // - Locate DH2 functions for entity spawn, gadget throw/place, AI reaction
    //   dispatch, and midnight-scene playback.
    // - InstallHookAdapter() for the chosen hook contracts, then register
    //   callbacks here. Use stable hookId names like "mio.hookmine.<target>".
    // - RequestPatch() only for small, well-validated byte patches.

    Log("No gameplay hooks installed yet (skeleton only).");
    Log("Next: RE Dishonored2.exe for gadget/AI hook points, then port DOTO hookmine decls/assets as a voidmod.");
    return true;
}

// Backward-compat export (bare dinput8/native load path).
extern "C" __declspec(dllexport) void InitMod() {
    OutputDebugStringA("[HookMine] InitMod() called (legacy export).");
}

BOOL APIENTRY DllMain(HMODULE, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        OutputDebugStringA("[HookMine] DLL_PROCESS_ATTACH");
    }
    return TRUE;
}
