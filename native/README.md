# MishimaSparks (native)

Our own TEKKEN 8 mod for the Mishima sparks of [`mishima-pewgf`](../mishima-pewgf/README.md), **without T8VFX and
without T8Mods**: one `MishimaSparks.asi` loaded by the Ultimate ASI Loader already in the game (`dinput8.dll`, MIT
licence), with its own `MishimaSparks.ini` and `MishimaSparks.log`.

**Status: milestone 2 of 5.** The `.asi` finds the engine and the battle data, and reads both fighters every frame
(move, game frame, input word), logging each move change. It changes one thing in the game: the fighters' class
vtable gets our function in its `ProcessEvent` slot, which only reads and then calls the game's own. Nothing is
called in the game and no effect is shown yet: `mishima-pewgf` (on T8Mods) stays the mod that shows the sparks.

| Milestone | What | State |
|---|---|---|
| 1 | Toolchain; the `.asi` loads and writes its own log | passed in game (2026-12-09) |
| 2 | Both fighters' move, frame and input read every frame, move changes logged (compared with `probe.py`) | built, awaiting the in-game test |
| 3 | 16-frame input history, perfect-input check, "spark here" decisions logged (compared with `T8Mods.log`) | |
| 4 | Niagara effect on the socket, sound, timing settings, colours, live ini reload | |
| 5 | Alone (T8Mods uninstalled), package, installer, per-spark selection | |

## Build
Needs the Visual Studio C++ build tools (2019 or later, x64; found with `vswhere`).
```
build.bat          -> build\MishimaSparks.asi (and its .pdb)
build.bat test     -> also the tests below
```
| Test | What it checks |
|---|---|
| `build\static_scan.exe [Polaris-Win64-Shipping.exe]` | maps the game exe from disk (nothing runs) and runs the mod's load-time pattern scans on it: use it on a new TEKKEN build before an in-game test |
| `build\hook_test.exe` | the vtable-slot hook on a fake vtable: callback, original still called, second install refused, a faulting callback stopped |
| `python tests\check_perfect.py` | the C++ perfect-input check against `mishima-pewgf/probe.py`'s `perfect_input()` on 30 000 histories, buttons 2 and 3 |

## Test (milestone 2)
1. Close TEKKEN 8 (and T8VFX).
2. Copy `build\MishimaSparks.asi` into `...\steamapps\common\TEKKEN 8\Polaris\Binaries\Win64` (next to `T8Mods.asi`).
3. Optional, to compare: `python -u mishima-pewgf\probe.py > probe.txt` once the game runs (Ctrl+C at the end).
4. Start TEKKEN 8, Practice (offline) with a Mishima: a few EWGFs (perfect and slow), other moves, ~1 minute;
   back to the menu, quit.
5. `MishimaSparks.log` (same folder; the previous one is kept as `MishimaSparks.prev.log`; times in UTC as in
   `T8Mods.log`). Each move change is logged twice, from two sources that should agree with each other and with
   `probe.py` (same frame numbers):
   - `HOOK P1 frame 123456  1788 -> 1801  perfect:2 | inputs, newest first: df+2 n f ...` (game thread),
   - `POLL P1 …` (a thread reading every millisecond, as `probe.py`);
   - at the end of the match `STATS HOOK|POLL Pn frames_seen=… (…%) gaps=…`, and once `PE_FUNCTION` lines: which
     functions `ProcessEvent` runs on the fighters, per frame (the one called once per frame per fighter is the
     game-thread tick for the next milestones);
   - `LINK` lines: where the player structs and the fighter actors point to each other (which actor is P1 / P2).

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
`LoadAsset_Blocking`…), and whether the three Niagara systems are loaded. Milestone 1 confirmed in game: all of them
are there, with the parameter layout of UE 5.0–5.2 (`FField` Next +0x20, Name +0x28, `FProperty` Offset +0x4C), and
the three effects are loaded in Practice.

**Reading the fighters every frame.** The player structs (`[root + 0x30 + side × 8]`) are TEKKEN's own data, not
Unreal objects; the fighters are actors of class `BP_Character_XXX_C`. `ProcessEvent` runs on those actors every frame
(T8Mods ticks on it too), so the mod puts its function in the `ProcessEvent` slot of their native class's vtable
(slot 77, shared by every fighter class): no code byte changes, and T8Mods' own hook inside `UObject::ProcessEvent`
keeps working. A polling thread reads the same data every millisecond, to compare.

## Files
| File | What it is |
|---|---|
| `src/main.cpp` | Entry point: finds the game, hooks the fighters at each match, the polling thread, the diagnostics |
| `src/log.*` | The log file next to the `.asi` |
| `src/mem.*` | PE sections, crash-proof reads, pattern scan |
| `src/ue.*` | Unreal objects, names, reflection, `ProcessEvent` |
| `src/game.*` | TEKKEN build, battle root, players |
| `src/hook.*` | `ProcessEvent` hook by vtable slot |
| `src/track.*` | Per-frame reading: move changes, 16-frame input history, perfect-input check |
| `tests/` | `static_scan.cpp`, `hook_test.cpp`, `perfect_test.cpp` + `check_perfect.py` |

## Legal
Nothing from T8VFX or T8Mods is used or shipped: they are only a behavioural reference (`T8Mods.log`). The Ultimate
ASI Loader (`dinput8.dll`) is MIT-licensed.
