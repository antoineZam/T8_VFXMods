# MishimaSparks (native)

Our own TEKKEN 8 mod for the Mishima sparks of [`mishima-pewgf`](../mishima-pewgf/README.md), **without T8VFX and
without T8Mods**: one `MishimaSparks.asi` loaded by the Ultimate ASI Loader already in the game (`dinput8.dll`, MIT
licence), with its own `MishimaSparks.ini` and `MishimaSparks.log`.

**Status: milestone 1 of 5.** The `.asi` loads, writes its log, and finds the engine and the battle data, **read
only**: no hook, no call into the game, no effect yet. `mishima-pewgf` (on T8Mods) stays the mod that shows the
sparks until this one does.

| Milestone | What | State |
|---|---|---|
| 1 | Toolchain; the `.asi` loads and writes its own log | built, awaiting the in-game test |
| 2 | Both fighters' move, frame and input read every frame, move changes logged (compared with `probe.py`) | |
| 3 | 16-frame input history, perfect-input check, "spark here" decisions logged (compared with `T8Mods.log`) | |
| 4 | Niagara effect on the socket, sound, timing settings, colours, live ini reload | |
| 5 | Alone (T8Mods uninstalled), package, installer, per-spark selection | |

## Build
Needs the Visual Studio C++ build tools (2019 or later, x64; found with `vswhere`).
```
build.bat          -> build\MishimaSparks.asi (and its .pdb)
build.bat test     -> also build\static_scan.exe
```
`build\static_scan.exe [Polaris-Win64-Shipping.exe]` maps the game exe from disk (nothing runs) and runs the mod's
load-time pattern scans on it: use it on a new TEKKEN build before an in-game test.

## Test (milestone 1)
1. Close TEKKEN 8 (and T8VFX).
2. Copy `build\MishimaSparks.asi` into `...\steamapps\common\TEKKEN 8\Polaris\Binaries\Win64` (next to `T8Mods.asi`).
3. Start TEKKEN 8, go to Practice (offline), stay ~5 s, leave to the menu, quit.
4. `MishimaSparks.log` is in the same folder (the previous session's is kept as `MishimaSparks.prev.log`).
   Times are UTC, as in `T8Mods.log`.

Remove the `.asi` to switch the mod off.

## How it finds the game (no data from T8Mods)
Found by our own analysis of the exe (TEKKEN 8 build 26651490, a custom Unreal Engine 5 build), then looked up at
run time by pattern and checked against what it points to:

| What | How |
|---|---|
| `GUObjectArray` | `FUObjectArray::IndexToObject` code (`48 8B 05 …  48 8B 0C C8 48 8D 04 D1`, 233 sites), majority vote; checked: chunk counts match the element counts, objects' `InternalIndex` match their slot (gives the `FUObjectItem` size) |
| `FNamePool` | its singleton constructor call (`48 8D 0D … E8 … C6 05 … 01`), vote; checked: entry 0 is `None`, the next `ByteProperty` (gives the header layout) |
| `ProcessEvent` | the first slot of `Default__Object`'s vtable whose code tests `FunctionFlags` (+0xB0) for `FUNC_Native` and `FUNC_HasOutParms` (slot 77 in this build) |
| Battle root | the root's constructor storing itself (`4C 89 35 … 41 88 5E 28 66 41 89 9E 88 00 00 00`, unique) |
| Player data | move +0x550, game frame +0x15C8, input word +0x2964, move frame +0x3B4 (as `probe.py`) |
| Wwise `PostEvent` | exported by name by the game exe (`AK::SoundEngine::PostEvent`) |

At the first match it also looks up, without calling them, the reflected functions the next milestones use
(`SpawnSystemAttached`, `DoesSocketExist`, `SetRelativeScale3D`, `K2_GetComponentsByClass`, `PostEventByName`,
`LoadAsset_Blocking`…) and logs their parameters, and whether the three Niagara systems are loaded.

## Files
| File | What it is |
|---|---|
| `src/main.cpp` | Entry point: starts a thread that logs what it finds, then watches for matches |
| `src/log.*` | The log file next to the `.asi` |
| `src/mem.*` | PE sections, crash-proof reads, pattern scan |
| `src/ue.*` | Unreal objects, names, reflection, `ProcessEvent` |
| `src/game.*` | TEKKEN build, battle root, players |
| `tests/static_scan.cpp` | The load-time scans on the exe on disk |

## Legal
Nothing from T8VFX or T8Mods is used or shipped: they are only a behavioural reference (`T8Mods.log`). The Ultimate
ASI Loader (`dinput8.dll`) is MIT-licensed.
