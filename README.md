# README.md
A practical Dishonored 2 (Steam, 1.77.9.0) hookmine mod prototype.

This repository/folder contains the **runtime DLL side** of the mod (the pull/stun behavior).  
The **visual side** (stun mine remapped to DOTO hookmine assets) is a separate voidmod (`game1_voidmod.index/resources`) built in `HookMineMod`.

> **Status:** experimental. The only versions that work well are **v11 and its branches** (`hookmine_pull_v11*`). Earlier versions are kept as research/history and have known crashes or broken behavior.

## What works (v11 branch)

- Hooks the stun mine sensor/filter and turns it into a single-target hookmine-like pull.
- Picks the **closest valid** NPC from the sensor list (excludes player/special handles and already-grabbed targets).
- Lets the **game apply its own native stun** to that single target (by calling the original filter with a 1-entry list), so the target is actually incapacitated.
- Suppresses the multi-target AoE/chain behavior by trimming the candidate list to one target.
- Nulls the arc/electricity endpoint so there is no visible lightning arc.
- Pulls/holds the grabbed NPC near the mine by teleporting it (smooth enough in practice, but still teleport-based).
- One grabbed target per mine; later mine activations only stun (game/native behavior path), which is acceptable.

### Branches
- `src/hookmine_pull_v11.cpp` - stable base.
- `src/hookmine_pull_v11_range_v2.cpp` - v11 base + enlarged detection radius (`RadioCm`, default 6000 cm) + experimental fast charge (`CargaMs`, default 1000 ms). **Best current version.**

## What does not work / known issues

- **No native hookmine component exists in `Dishonored2.exe`** (`arkCpntHookMine*` symbols/classes not present). A true 1:1 DOTO hookmine cannot be recreated by data patching alone.
- **Teleport feel:** movement is done with the game's teleport function (`RVA 0x87D1E0`), so it can look like snapping/teleport, especially at high speed.
- **Only the first mine charge pulls; 2nd/3rd only stun:** by design in the current v11 logic (one active grab per mine). The game-side mine state still progresses.
- **No real lethal mode.** Stun mine is non-lethal; there is no confirmed safe kill/damage RVA used by this mod.
- **Charge-time patch is uncertain.** `v11_range_v2` lowers candidate config/component fields (`cfg+0x9C/0x90/0x8C`, `mine+0x14C/0x148`) when they look like time values. The activation routine reads `cfg+0x9C` as a timer multiplier, but in-game cooldown may be initialized earlier or use another field.
- **Range can still be limited by the engine sensor.** The mod enlarges the filter radius check (`cfg+0xA0`) and its own selection radius, but candidates must already be present in the sensor list passed to the filter.
- **Pick-up/body interaction:** while held, the mod keeps correcting position; with very long/infinite hold this can conflict with body pickup. Use `HoldMs` (e.g. 8000) if needed.
- **v12-v14 (smooth pull experiments) are not recommended:** they introduced re-stun storms, mine-position drift (target followed moving mine physics -> NPC flew away), and bad pickup behavior.

## Key discoveries (Dishonored2.exe 1.77.9.0, Steam)

### RVAs (verified)
`RVA = file offset + 0xC00` for `.text` (do **not** subtract `0xC00`).

| Name | RVA | Notes |
|---|---:|---|
| STUN filter (hook target) | `0x44A720` | `arkCpntStunMine` sensor/filter; signature `48 8B C4 48 89 48 08 55 56 57 41 54 41 55` |
| Resolve handle | `0x7B5E00` | handle -> entity |
| Entity origin/position | `0x878230` | writes float[3] |
| Teleport | `0x87D1E0` | teleport(pos, mat3, bool) |
| Game global | `0x39A5290` | used to reach handle manager (`+0x3130B0`) |

### Stun mine filter behavior
- Function: `void Filter(uint8_t* mine, uint8_t* list)` (`rcx=mine`, `rdx=list`).
- Mine world position comes from `*(mine+0x10) + 0x300`.
- Mine config comes from `*(mine+0x08)`; radius is read from `cfg+0xA0` (squared for distance test).
- List count: `*(uint32_t*)(list+8) & 0xFFFFFF`; entries are `0x40` bytes; first dword is entity handle.
- The filter computes/marks victims and writes arc endpoint into entry (`+0x20..`); it does **not** directly apply the stun effect.
- The game applies native stun based on the resulting list/state.

### Mine state
- `mine+0x2C` observed states: `2` = armed/active, `4` = detonated/stun-applied (about ~300 ms after trigger).
- Releasing grabbed NPCs on state `4` was wrong (v6 bug) because the grab should survive the detonation.

### v4 crash root cause
- v4 used wrong RVAs (`-0xC00` "adjustment"), hooking mid-instruction (`byte AC ...`) and causing crashes on mine install/activation.

## Build

Requires MinGW-w64 g++ (project was built with `A:\msys64\ucrt64\bin\g++.exe`).

```bat
A:\msys64\ucrt64\bin\g++.exe -shared -O2 -std=c++17 -static -static-libgcc -static-libstdc++ -s ^
  -o dist\hookmine_pull_v11_range_v2.dll src\hookmine_pull_v11_range_v2.cpp
```

## Compiled DLLs / deployment

The `dist/` folder contains compiled DLLs:

- `dist/hookmine_pull_v11_range_v2.dll` - best current build (v11.2-range-fast).
- `dist/hookmine_pull_v11*.dll` - v11 / v11 range builds.
- `dist/dinput8.dll` - **D2ModLoader** (mod loader). This is the loader placed in the game root; it loads native mods from `NativeMods/`.

### How to use

1. Copy `dist/dinput8.dll` (D2ModLoader) to the game root if you don't already have it:
   ```text
   B:\SteamLibrary\steamapps\common\Dishonored2\dinput8.dll
   ```
2. Copy the hookmine DLL to `NativeMods/`:
   ```text
   B:\SteamLibrary\steamapps\common\Dishonored2\NativeMods\dinput8_HookminePull.dll
   ```
3. Place `dinput8_HookminePull.ini` next to the deployed DLL (optional, defaults apply).

### Loader compatibility

This DLL is designed to work **with D2ModLoader** (`dinput8.dll` in the game root). D2ModLoader loads DLLs from `NativeMods/` and calls their `InitMod()` export.

It is **not** a standalone replacement for the game's DirectInput8 DLL: its `DirectInput8Create` export returns `E_NOTIMPL` and does not forward to the real `dinput8.dll`, so using it alone as `Dishonored2/dinput8.dll` would break input. Use it as a NativeMods plugin loaded by D2ModLoader.

## Config (`dinput8_HookminePull.ini`)

Placed next to the deployed DLL:

```ini
[HookMine]
DistanciaCm=35      ; final distance to mine center
RadioCm=6000        ; max detection/grab range
DuracionMs=250      ; initial pull duration
HoldMs=8000         ; max hold time (0 = indefinite)
CargaMs=1000        ; experimental mine charge/recharge (ms)
Letal=0             ; reserved / experimental
```

## Source layout

- `src/` - all source/batch files (all versions kept for history).
- `dist/` - built DLLs.
- `mod.json` - mod metadata.
- `dinput8_HookminePull.ini` (runtime, next to deployed DLL) - runtime config.

## Safety / notes

- Do **not** patch `Dishonored2.exe` on disk for this mod; use the proxy DLL.
- The hook is installed at runtime and chains if an existing absolute jmp hook is present.
- This project was reverse-engineered experimentally; offsets/RVAs are specific to Dishonored 2 1.77.9.0 Steam.
