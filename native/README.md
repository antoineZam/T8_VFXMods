# MishimaSparks (native)

Our own TEKKEN 8 mod for the Mishima sparks of [`mishima-pewgf`](../mishima-pewgf/README.md), **without T8VFX and
without T8Mods**: one `MishimaSparks.asi` loaded by the Ultimate ASI Loader already in the game (`dinput8.dll`, MIT
licence), with its own `MishimaSparks.ini` and `MishimaSparks.log`.

**Status: milestone 3 of 5.** The `.asi` reads both fighters every frame on the game thread and, when a spark's
electric starts, logs the decision T8Mods would take: spark on a perfect input (f, n or d, df+button on three frames
in a row), or on every electric of a side with no input data (CPU / dummy). It changes one thing in the game: the
fighters' class vtable gets our function in its `ProcessEvent` slot, which only reads and then calls the game's own.
Nothing is called in the game and no effect is shown yet: `mishima-pewgf` (on T8Mods) stays the mod that shows the
sparks.

| Milestone | What | State |
|---|---|---|
| 1 | Toolchain; the `.asi` loads and writes its own log | passed in game (2026-12-09) |
| 2 | Both fighters' move, frame and input read every frame, move changes logged (compared with `probe.py`) | passed in game (2026-12-09): 100 % of frames, 206/206 move changes as `probe.py`, perfect flags = T8Mods' 16 decisions |
| 3 | 16-frame input history, perfect-input check, "spark here" decisions logged (compared with `T8Mods.log`) | built, awaiting the in-game test |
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
| `build\decide_test.exe` | the spark decision: perfect or slow EWGF / EWGK, the other button, CPU / dummy side (no input data) |

## Test (milestone 3)
1. Close TEKKEN 8 (and T8VFX).
2. Copy `build\MishimaSparks.asi` into `...\steamapps\common\TEKKEN 8\Polaris\Binaries\Win64` (next to `T8Mods.asi`,
   which stays installed: its `T8Mods.log` is the reference).
3. Start TEKKEN 8, Practice (offline): a Mishima against a fighter of another class, perfect and slow EWGFs; then
   Character Select from the Practice menu, another Mishima, again. Back to the menu, quit.
4. `MishimaSparks.log` (same folder; times in UTC as in `T8Mods.log`):
   - `SIDES P1 = BP_Character_GRL_C_… (BP_Character_GRL_C), P2 = …, from …`: which fighter actor plays each side;
   - `DECISION SPARK    kazuya_pewgf P1 frame … 1788 -> 1801: perfect f,n,df+2 | inputs …` /
     `DECISION NO_SPARK … not a perfect input`, one per electric, to compare with T8Mods' `RULE_MOVE` + `RULE_EFFECT` /
     `RULE_NOT_JUST_FRAME` at the same time; `DECISIONS …: spark n, no spark m` at the end of each match;
   - `MOVE P1 frame …` on every move change, as `probe.py` shows them;
   - diagnostics for the side mapping: `PLAYER_REF`, `ROOT_REF`, `CLASS_PROPS` / `ACTOR_PROP`, `MOTION_SHIFT`,
     `MOTION_SHIFT_VOTES`.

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

**Milestone 2 confirmed in game**: the fighters' Blueprint `ReceiveTick` runs exactly once per frame per fighter
actor, so the hook saw 100 % of the frames of both sides, with no gap; the move changes match `probe.py` one for one.
A thread polling every millisecond (as `probe.py`) saw the same move changes but sometimes read the input word before
the game had written that frame's value: it was dropped, the game-thread reading is the reference (its perfect-input
flags gave exactly T8Mods' 16 decisions of that session).

**Reading the fighters every frame.** The player structs (`[root + 0x30 + side × 8]`) are TEKKEN's own data, not
Unreal objects; the fighters are actors of class `BP_Character_XXX_C`. `ProcessEvent` runs on those actors every frame
(T8Mods ticks on it too), so the mod puts its function in the `ProcessEvent` slot of their native class's vtable
(slot 77, shared by every fighter class): no code byte changes, and T8Mods' own hook inside `UObject::ProcessEvent`
keeps working.

**Which actor plays which side.** The player struct holds no direct pointer to its actor, and Practice keeps a third
fighter actor alive. At each match the mod tries two independent ways and logs the result (`SIDES`): the Unreal
objects each player struct points to, followed up their `Outer` chain to a fighter actor; and votes on which actor
receives `PolarisCharacterActor:OnPlayerMotionShift` right after a side's move changed. Until the sides are known, a
decision matches the rules on the classes of the fighter actors present (logged as such).

## Files
| File | What it is |
|---|---|
| `src/main.cpp` | Entry point: finds the game, hooks the fighters at each match, logs the spark decisions |
| `src/log.*` | The log file next to the `.asi` |
| `src/mem.*` | PE sections, crash-proof reads, pattern scan |
| `src/ue.*` | Unreal objects, names, reflection, `ProcessEvent` |
| `src/game.*` | TEKKEN build, battle root, players |
| `src/hook.*` | `ProcessEvent` hook by vtable slot |
| `src/track.*` | Per-frame reading: move changes, 16-frame input history, perfect-input check |
| `src/rules.*` | The six sparks (fighter class, electric move, button, socket) and the spark decision |
| `src/fighters.*` | The fighter actors, which one plays each side, the mapping diagnostics |
| `tests/` | `static_scan.cpp`, `hook_test.cpp`, `perfect_test.cpp` + `check_perfect.py`, `decide_test.cpp` |

## Legal
Nothing from T8VFX or T8Mods is used or shipped: they are only a behavioural reference (`T8Mods.log`). The Ultimate
ASI Loader (`dinput8.dll`) is MIT-licensed.
