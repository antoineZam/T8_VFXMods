# MishimaSparks (native)

Our own TEKKEN 8 mod for the Mishima sparks of [`mishima-pewgf`](../mishima-pewgf/README.md), **without T8VFX and
without T8Mods**: one `MishimaSparks.asi` loaded by the Ultimate ASI Loader already in the game (`dinput8.dll`, MIT
licence), with its own `MishimaSparks.ini` and `MishimaSparks.log`.

**Status: milestone 4 of 5.** The `.asi` shows the sparks itself: when a spark's electric starts on a perfect input
(f, n or d, df+button on three frames in a row), or on every electric of a side with no input data (CPU / dummy), it
attaches the Niagara effect to the fighter's socket, re-spawns it on the spark's timing and plays the sound.
Settings in `MishimaSparks.ini`, applied when the file is saved; a value that cannot be used (unknown colour, not a
number) keeps the one in force and the log says why (`NOT AS WRITTEN: …`). T8Mods can stay installed during the tests (its
sparks are switched off in its `T8Mods.ini` to see ours alone); milestone 5 removes it.

| Milestone | What | State |
|---|---|---|
| 1 | Toolchain; the `.asi` loads and writes its own log | passed in game (2026-12-09) |
| 2 | Both fighters' move, frame and input read every frame, move changes logged (compared with `probe.py`) | passed in game (2026-12-09): 100 % of frames, 206/206 move changes as `probe.py`, perfect flags = T8Mods' 16 decisions |
| 3 | 16-frame input history, perfect-input check, "spark here" decisions logged (compared with `T8Mods.log`) | passed in game (2026-12-09): 16/16 decisions as T8Mods; sides from the actors' `PlayerNumber` |
| 4 | Niagara effect on the socket, sound, timing settings, colours, live ini reload | built, awaiting the in-game test |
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
| `build\settings_test.exe` | `MishimaSparks.ini`: written with the defaults when missing, read back, values clamped, re-read after a change |
| `build\rollback_test.exe` | the frame counter going back a few frames (rollback): a perfect EWGF played again stays perfect, frames played again with other inputs count, a new round starts a new history |
| `build\schedule_test.exe` | when the effects appear: +1, +4, +7, +10, +13 frames with the defaults (T8Mods' 5 per spark), move ending early, once, until the move ends, max |

## Test (milestone 4)
1. Close TEKKEN 8 (and T8VFX).
2. Copy `build\MishimaSparks.asi` into `...\steamapps\common\TEKKEN 8\Polaris\Binaries\Win64`. If T8Mods is still
   installed, set its six spark keys to 0 in `T8Mods.ini` (`kazuya_pewgf = 0`, …, `reina_pewgk = 0`) to see ours alone.
3. Start TEKKEN 8 (the first start writes `MishimaSparks.ini`), Practice (offline) with a Mishima: perfect EWGFs →
   the spark on the right fist with its sound; slow EWGFs → nothing. With Reina, perfect EWGKs → the spark on the left
   foot. While playing, change `MishimaSparks.ini` and save (a colour, `_scale`, a spark `= 0`): the next spark
   follows it.
4. `MishimaSparks.log` (same folder; times in UTC as in `T8Mods.log`):
   - `SIDE P1 = BP_Character_ZBR_C_… (BP_Character_ZBR_C)`, `COMPONENTS P1 …: n skeletal meshes …; AkComponent …`;
   - `DECISION SPARK|NO_SPARK <spark> P1 frame … : <reason> | inputs …` at each electric;
   - `SPARK_SOCKET <spark> P1 R_Hand found on <mesh>` (once per fighter and socket), then
     `SPARK_EFFECT <spark> P1 component=… socket=R_Hand color=blue scale=1.5 at +1` (+4, +7, +10, +13) and
     `SPARK_SOUND <spark> P1 Play_SE_Just playing_id=…`, as T8Mods' `RULE_EFFECT` / `RULE_SOUND`;
   - `SETTINGS re-read: …` when the ini is saved; `EFFECTS this match: n effects, n sounds` at the end of a match.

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

**Rollback.** In matches with rounds the game sometimes goes back a few frames and plays them again (each
fighter's frame counter goes back, then forward over the same numbers). A frame counter that goes back by up to 30
frames is taken as such: only the inputs of the frames played again are forgotten (and the move before them is known
from the last 32 frames), so a perfect input made before stays visible; the electric played again is decided once
(a new decision only if the outcome changes) and its effects are not spawned twice. Further back is a new round: the
history starts again. The log shows the first `ROLLBACK` lines of each side and `rollbacks=` in `STATS` at the end of
a match. (Before 0.4.4 the history was cleared at each such step: Jin's perfect EWGFs in a match with rounds could not
be seen.)

**Which actor plays which side.** The player struct holds no pointer to its actor, and Practice keeps a third fighter
actor alive (`BP_Character_DEK_C`). The fighter class has a reflected property `PlayerNumber`
(`PolarisCharacterActor`, +0x7AC in this build, looked up by name): 0 on P1's actor, 1 on P2's, 2 on the extra one
(checked against T8Mods' own P1 / P2 actors). The hook reads it on every actor that ticks, so a character change takes
effect as soon as the new fighter ticks (an actor takes a side when the one holding it has not ticked for 200 ms).

**The spark.** At the first spawn on a fighter, the mod picks, among its skeletal mesh components (found in
`GUObjectArray` by their `Outer` and class), the one for which `SceneComponent:DoesSocketExist(R_Hand / L_Foot)` is
true. Each effect is `NiagaraFunctionLibrary:SpawnSystemAttached(system, that mesh, socket, offset 0, keep relative
offset, auto destroy)` then `SetRelativeScale3D(scale)`, called through `ProcessEvent` on the game thread with the
parameter offsets read from reflection. The socket names are found in the name pool; the colours' effects are looked
up by path and kept loaded (`AddToRoot`); one that is not in memory is loaded by the game on its thread
(`KismetSystemLibrary:MakeSoftObjectPath` → `Conv_SoftObjPathToSoftObjRef` → `LoadAsset_Blocking`, one per frame,
only for the colours a spark that is on uses). The sound goes through the exe's Wwise export
`AK::SoundEngine::PostEvent` on the fighter's `AkComponent` (its playing id is logged), else
`AkGameplayStatics:PostEventByName` on the actor (the fighters have no `AkComponent` in this build). A call that faults
switches the effects off for the session (logged), the game goes on.

**Colours.** A Niagara spark cannot be recoloured in this game: the three sparks expose one user parameter only
(`User.AttackLineLength`), the blue and the red one share the same material (vertex colour × mask, no colour
parameter), and the particles' colours are compiled into the emitters' scripts (no rapid-iteration parameters left
in the cooked game). So a colour is another effect of the game. The game's own hit spark `ns_ef_cmnhit00` exposes a
colour parameter, `User.PolarisColor` (the way the game colours its hits), and shows well on the fist: the mod sets it
on each effect it spawns (`NiagaraComponent:SetVariableLinearColor`, also `SetVariableVec4` in case the parameter is
typed Vector4; `SetVariableFloat` for one number). `purple`, `pink`, `green`, `cyan`, `orange` and `white` are that
hit spark in those colours, and any colour can be made the same way. Black cannot show on a glowing (additive) effect.
Tried and dropped (they stay invisible on a fighter): Reina's lightning effects (`NS_EF_Zbr_HandLightning01`,
`NS_EF_Zbr_lightnig01`, driven by the game itself), the stage spark burst `NS_EF_ST18_Spark_Box` (a stage material that
fades near the camera), Reina's spark `NS_EF_Zbr_SparkXAxis`.

## Settings (`MishimaSparks.ini`, applied when saved)
Written with the defaults at the first start, same keys as `mishima-pewgf`'s `T8Mods.ini`. `<spark>` is
`kazuya_pewgf`, `devil_jin_pewgf`, `reina_pewgf`, `reina_pewgk`, `heihachi_pewgf` or `jin_pewgf`.

| Key | Default | |
|---|---|---|
| `enabled` | `1` | every spark on / off |
| `<spark>` | `1` | on / off |
| `<spark>_color` | `blue` (Devil Jin: `red`) | a colour: `blue`, `red`, `gold`, `purple`, `pink`, `green`, `cyan`, `orange`, `white`, or one added with `effect_<name>` |
| `<spark>_scale` | `1.5` | 0.5 to 3 |
| `<spark>_delay` | `1` | frames after the electric starts |
| `<spark>_until_end` / `_duration` | `0` / `15` | until the move ends, or for N frames (1 to 120) |
| `<spark>_every` | `3` | frames between two effects (0 = once, 2 to 10) |
| `<spark>_max` | `20` | effects per move, 1 to 50 |
| `sound` | `Play_SE_Just,Play_SE_Just` | Wwise events played when the first effect appears (empty = none) |
| `effect_<name>` | `blue`, `red`, `gold`: the sparks of `mishima-pewgf`; the others: the hit spark `ns_ef_cmnhit00` | the Niagara system of a colour (`/Game/…/NS_X.NS_X`): changes a colour or adds one; loaded by the game if it is not in memory |
| `effect_<name>.<parameter>` | `purple.polariscolor = 0.45, 0.05, 0.9, 1`, `pink` `1, 0.2, 0.6`, `green` `0.1, 0.9, 0.2`, `cyan` `0.1, 0.8, 1`, `orange` `1, 0.4, 0.05`, `white` `1, 1, 1` | a user parameter the effect exposes (`User.` is added), set on each spawned effect: `r, g, b[, a]` (0 and up, above 1 glows more) or one number. A colour of one's own: `effect_violet = <the hit spark's path>` + `effect_violet.polariscolor = 0.6, 0, 1` |
| `log_moves` | `0` | every move change in the log (to compare with `probe.py`) |

## Files
| File | What it is |
|---|---|
| `src/main.cpp` | Entry point: finds the game, hooks the fighters, spark decisions, watch thread (matches, ini) |
| `src/log.*` | The log file next to the `.asi` |
| `src/mem.*` | PE sections, crash-proof reads, pattern scan |
| `src/ue.*` | Unreal objects, names, reflection, `ProcessEvent` |
| `src/game.*` | TEKKEN build, battle root, players |
| `src/hook.*` | `ProcessEvent` hook by vtable slot |
| `src/track.*` | Per-frame reading: move changes, 16-frame input history, perfect-input check |
| `src/rules.*` | The six sparks (fighter class, electric move, button, socket) and the spark decision |
| `src/fighters.*` | The fighter actors, which one plays each side (`PlayerNumber`), their components |
| `src/effects.*` | The effect on the socket, its timing, the sound |
| `src/settings.*` | `MishimaSparks.ini` |
| `tests/` | `static_scan.cpp`, `hook_test.cpp`, `perfect_test.cpp` + `check_perfect.py`, `decide_test.cpp`, `settings_test.cpp`, `schedule_test.cpp` |

## Legal
Nothing from T8VFX or T8Mods is used or shipped: they are only a behavioural reference (`T8Mods.log`). The Ultimate
ASI Loader (`dinput8.dll`) is MIT-licensed.
