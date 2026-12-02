# t8mods-ext

Kazuya's **blue spark on 13f EWGF** for **Reina, Heihachi and Jin**, done the way T8Mods does it
for Kazuya and Devil Jin.

[T8VFX](https://github.com/johvtsu/T8VFX) installs **T8Mods**, a native TEKKEN 8 mod. T8Mods reads
"effect on a move" recipes from `T8Mods.rules`, but a rule could only check `condition = none` or
`just_frame_df2`; the 13f EWGF check (f, n or d, df+2 on three frames in a row) only existed in the
dll's code for Kazuya and Devil Jin. This folder:

- **adds `condition = ewgf_13f`** to T8Mods: a rule with it runs the dll's own 13f check, the one
  behind Kazuya's and Devil Jin's 13f EWGF spark, so any fighter / move can use it;
- **adds three rules** using it: Reina, Heihachi and Jin get Kazuya's blue spark on their 13f EWGF
  (same effect, hand, sound, size, density, max sparks and duration as Kazuya).

| File | What it is |
|---|---|
| `patch_t8mods.py` | Patches the T8Mods dll to add `condition = ewgf_13f` (T8Mods v2.2.31) |
| `mishima_13f.rules` | The Reina / Heihachi / Jin rules, added to `T8Mods.rules` |
| `mishima_13f.ini` | Their settings, added to `T8Mods.ini` |
| `install.py` | Puts all of the above into your TEKKEN 8 install (and removes it) |
| `probe.py` | Shows a fighter's move numbers live, to write new rules |

Python 3 is enough: no package to install.

## Install
1. Install T8Mods with T8VFX (red **Install** button) and close TEKKEN 8.
2. In T8VFX, Settings → Updates: turn off **Check for updates when Windows starts** and
   **Keep T8VFX near the clock**, then quit T8VFX. An update of T8Mods would replace the patched dll.
3. Run:
   ```
   python install.py
   ```
   It finds TEKKEN 8 through Steam (or `--game "<TEKKEN 8 folder>"`), patches `T8Mods.asi` /
   `dsound.dll` (the original is kept as `.orig`), adds the rules at the end of `T8Mods.rules` and the
   missing settings to `T8Mods.ini`. Running it again is safe: the rules block is replaced, settings
   you changed are kept.

**After opening T8VFX again, run `python install.py` again.** If T8VFX brought a new T8Mods version,
the patch refuses it (`unknown T8Mods build`) until it is ported to that version.

Uninstall: `python install.py --uninstall` (original dll back, rules and settings blocks removed).

## Settings (`T8Mods.ini`, applied when the file is saved)
| Key | Default | |
|---|---|---|
| `reina_open_air_electric` / `heihachi_open_air_electric` / `jin_open_air_electric` | `1` | on / off |
| `<fighter>_ewgf_scale` | `1.5` | spark size, 0.5 to 3 |
| `<fighter>_ewgf_every` | `3` | frames between two sparks (0 = once, 2 to 10) |
| `<fighter>_ewgf_max` | `20` | sparks per move, 1 to 50 |
| `<fighter>_ewgf_until_end` / `_duration` | `0` / `15` | until the move ends, or for N frames (1 to 120) |
| `<fighter>_ewgf_delay` | `1` | frames after the electric starts |

`<fighter>` is `reina`, `heihachi` or `jin`. On the CPU / dummy side (no input data) every electric
gets the spark, as for Kazuya.

## A 13f effect on another move
Any rule can use the condition. Find the move number with the probe (TEKKEN 8 running, practice mode):
```
python probe.py --side 1 --only-13f
```
Do a few 13f inputs, then Ctrl+C: the summary lists the moves that started on a 13f input. On a 13f
EWGF the game goes through a 1-frame move first; use the move it lands on (the most frequent one).
Then add a rule in a new `*.rules` file of this folder (and its settings in a `*.ini` file) and run
`install.py`:
```ini
[rule my_fighter_13f_spark]
character = BP_Character_XXX_C
move      = 1234
effect    = blue_spark
hand      = right
condition = ewgf_13f
stop      = move_end
```
T8Mods reads 32 rules at most.

## How the patch works
The dll keeps a 16-frame input history per fighter for its rules, in the same layout as the one its
Kazuya code checks. The patch (three short code blocks in unused bytes of the dll, with their unwind
info) makes the rules parser accept `ewgf_13f`, stores it as a second value of the rule's just-frame
flag, and when the rule's move starts, calls the dll's 13f check on that history instead of the
just-frame check. A non-13f EWGF is logged as `RULE_NOT_JUST_FRAME` in `T8Mods.log`.
The patch only applies to the T8Mods build it was made for (checked by sha256) and checks every byte
it replaces.

T8VFX and T8Mods are made by [johvtsu](https://www.patreon.com/johvtsu); this folder only adds to them.
