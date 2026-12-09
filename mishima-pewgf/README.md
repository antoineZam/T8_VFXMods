# Mishima PEWGF spark

Kazuya's **spark on a perfect (13f) EWGF** for every Mishima: **Kazuya, Devil Jin, Reina,
Heihachi and Jin**, blue (red for Devil Jin, like his own). A 13f EWGF is f, n (or d), df+2 on
three frames in a row; a slower EWGF gets no spark. **Reina's perfect EWGK** (f, n or d, df+3 on three
frames in a row) gets the same spark on her left foot. It is a 15f move, so not a "13f" one; a slower
EWGK gets no spark.

It runs on **T8Mods**, the TEKKEN 8 mod engine that [T8VFX](https://github.com/johvtsu/T8VFX)
installs, but on its own: once installed, the T8VFX app and its other mods are not needed.

| Fighter | Electric move | Moves on the way (1 frame) |
|---|---|---|
| Kazuya | 1801 | 1788, 1786 |
| Devil Jin | 1791 | 1783, 1780 |
| Reina | 1845 | 1834, 1841 |
| Heihachi | 1776 | 1771, 1769 |
| Jin | 1937 | 1931, 1932 |
| Reina, EWGK | 1861 | 1834, 1841 |

Found with `probe.py` on TEKKEN 8 build 26651490 (Kazuya's and Devil Jin's match T8Mods' own numbers).
Reina's EWGK: 1861 when 3 is pressed on the same frame as df, however slow the motion; 3 one frame
later goes 1843 -> 1862.

## Requirements
- Windows, TEKKEN 8 on Steam, Python 3 (nothing else to install).
- T8Mods in the game folder, installed **once** by T8VFX. Supported T8Mods build: **2.2.32**.

## Install
1. Install T8Mods once with T8VFX (red **Install** button).
2. In T8VFX, Settings → Updates: turn off **Check for updates when Windows starts** and
   **Keep T8VFX near the clock**, then quit T8VFX (right-click its icon near the clock → Quit).
   While T8VFX runs, it puts its own T8Mods files back.
3. Close TEKKEN 8 and run:
   ```
   python install.py
   ```
   It finds TEKKEN 8 through Steam (or `--game "<TEKKEN 8 folder>"`), then:
   - patches the T8Mods dll (`T8Mods.asi` or `dsound.dll`) to add `condition = ewgf_13f` and
     `condition = perfect_df3`; the original is kept as `<dll>.orig` (a dll patched by an older version
     of this mod is patched again from it);
   - writes `T8Mods.rules` with the six rules of this mod only;
   - writes `T8Mods.ini` with this mod's settings and the mods built into the T8Mods dll switched
     off (`t8mods_own_mods` in `mod/pewgf.json`; T8VFX's other mods are rules, gone with its
     `T8Mods.rules`);
   - keeps T8VFX's `T8Mods.rules` / `T8Mods.ini` as `*.t8vfx`.

   It checks everything before writing anything, and refuses (saying why) when TEKKEN 8 or T8VFX
   is running, T8Mods is missing or paused, or the T8Mods build is not supported.

Running it again is safe: the values you changed in `T8Mods.ini` are kept.

**Do not open T8VFX afterwards**: it would put its own files back (if you do, run `install.py` again).

**After a TEKKEN 8 update**, T8Mods pauses itself until it knows the new game version. Open T8VFX
once so it updates T8Mods, quit it, and run `install.py` again. If that update brought a new T8Mods
build, the patch has to be ported to it first (see [For developers](#for-developers)).

`python install.py --status` says what is installed. `python install.py --uninstall` puts back the
original dll and T8VFX's files: open T8VFX to use its mods again.

## Settings (`T8Mods.ini`, applied in game when the file is saved)
`<fighter>` is `kazuya`, `devil_jin`, `reina`, `heihachi` or `jin`. Reina's EWGK has the same keys
with `reina_pewgk` (`reina_pewgk`, `reina_pewgk_color`, …).

| Key | Default | |
|---|---|---|
| `<fighter>_pewgf` | `1` | on / off |
| `<fighter>_pewgf_color` | `blue` (Devil Jin: `red`) | `blue`, `red` or `gold` |
| `<fighter>_pewgf_scale` | `1.5` | spark size, 0.5 to 3 |
| `<fighter>_pewgf_every` | `3` | frames between two sparks (0 = once, 2 to 10) |
| `<fighter>_pewgf_max` | `20` | sparks per move, 1 to 50 |
| `<fighter>_pewgf_until_end` / `_duration` | `0` / `15` | until the move ends, or for N frames (1 to 120) |
| `<fighter>_pewgf_delay` | `1` | frames after the electric starts |

Same look as Kazuya's / Devil Jin's 13f EWGF spark in T8VFX (right fist, sound `Play_SE_Just`); the EWGK
spark is on the `L_Foot` bone (`socket` of the move in `mod/pewgf.json`). On the CPU / dummy side (no
input data) every electric gets the spark, as in T8Mods.

## Add a fighter
1. Start TEKKEN 8, then `python probe.py --side 1 --only-13f`, pick the fighter as player 1, do a
   few 13f EWGFs, Ctrl+C. The summary lists the moves that started on a 13f input: the electric is
   the one the game lands on after a 1-frame move.
2. Add a line to `fighters` in `mod/pewgf.json` (key, name, game class `BP_Character_XXX_C`,
   electric move, and optionally `settings` to change a default for that fighter, as Devil Jin's
   `"color": "red"`), then run `install.py`. T8Mods reads 32 rules at most.

Another move of a fighter goes in its `moves` list, as Reina's EWGK: `key` (the rule and ini prefix is
`<fighter>_<key>`), `what`, `move`, `before`, `condition` (`ewgf_13f` or `perfect_df3`), and `socket`
(`hand` = the right fist, or a bone such as `L_Foot`); anything left out is the fighter's EWGF value.

## The probe (`probe.py`)
Shows the move numbers of a running TEKKEN 8 (read only) and flags the moves that started on a perfect
electric input made with the button you choose: f, n (or d), df+<button> on three frames in a row.
```
python probe.py --side 1 --only-perfect              button 2 (default): the 13f EWGF (--only-13f also works)
python probe.py --side 1 --only-perfect --button any  any button: the summary says which bit made each move
python probe.py --side 1 --button 0x8000             a button given by its bit in the input word
```
Only the bits of buttons 2 and 3 in the input word are known (`BUTTON_BITS` in `probe.py`: 2 = `0x8000`,
3 = `0x1000`, measured on Reina's f,n,d,df:3). For another button (a cd1 or cd4), run with `--button any`, do a few perfect inputs with that
button, then Ctrl+C: the summary gives, for each move, the bit of the button that made it. Test it with
`--button 0x<bit>`, or write it in `BUTTON_BITS` to use `--button <number>`. The patch's conditions know
buttons 2 (`ewgf_13f`) and 3 (`perfect_df3`).

## Files
| File | What it is |
|---|---|
| `install.py` | Installs / uninstalls the mod, writes `T8Mods.rules` and `T8Mods.ini` |
| `mod/pewgf.json` | The mod: fighters and their moves, effects, sound, default settings |
| `patch_t8mods.py` | Adds `condition = ewgf_13f` / `perfect_df3` to a T8Mods dll (also usable alone, see `--help`) |
| `patches.json` | The patch of each supported T8Mods build (generated by `tools/build_patch.py`) |
| `probe.py` | Shows the move numbers of a running game (read only), flags perfect inputs on a chosen button |
| `t8env.py` | Finds the game folder, running programs and `T8Mods.game`'s memory offsets |
| `tools/` | For developers (below) |

## How the patch works
T8Mods' rules can only check `condition = none` (and `just_frame_df2`, `combo_counted`). Kazuya's
and Devil Jin's 13f spark is a check compiled in the dll that reads the fighter's last 16 frames
of input. The rules engine keeps the same 16-frame history for every fighter, so the patch lets a
rule call that same check: the parser accepts `ewgf_13f`, the loader stores it as a second value of
the rule's just-frame flag, and when the rule's move starts the dll runs Kazuya's 13f check on that
history. `perfect_df3` is a third value of that flag: it runs a copy of that check that takes the
button as a parameter, with button 3 (`0x1000`); the emulator checks that this copy, given button 2,
answers like the dll's own check. The code is four short blocks in unused bytes of the dll, with unwind
info chained to the functions they run in (the copied check is a leaf function and needs none). The
patch only applies to the exact builds it was made for (sha256), checks every byte it replaces and the
result's hash. T8Mods 2.2.31 is no longer supported: the new code does not fit in its unused bytes.

In `T8Mods.log`, an EWGF (or EWGK) that is not perfect shows as `RULE_NOT_JUST_FRAME … (2 not pressed on the
same frame as down-forward)`, and the rules as `just frame df+2 only`: those texts belong to the
just-frame check the patch reuses.

## For developers
```
pip install -r tools/requirements.txt
python tools/build_patch.py <T8Mods.asi of each build>     # writes patches.json
python tools/verify_patch.py <T8Mods.asi of each build>    # runs the patched code in an emulator
python tools/test_install.py <folder of T8VFX's T8Mods files per build>   # installer scenarios
```
To support a new T8Mods build: add a spec to `tools/build_patch.py` (find the parser, loader and
move-start code again from the strings `just_frame_df2`, `condition (none|…`, `RULE_NOT_JUST_FRAME`,
and the 13f check), run `build_patch.py`, then `verify_patch.py` and `test_install.py`. Also check
that `t8mods_own_mods` in `mod/pewgf.json` still lists the on/off key of every mod built into that
build (the master switches read by the dll, not their `_gold` / `_scale` / … options):
`test_install.py` fails if a listed key is gone, not if a new one is missing.

## Credits
T8VFX and T8Mods are made by **johvtsu** ([Patreon](https://www.patreon.com/johvtsu)). This folder
contains none of their files: only a patch script, a rule recipe, settings and tools that work on
top of an existing install.
