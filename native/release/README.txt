MishimaSparks 0.5.0 (beta) - the electric spark on perfect EWGFs, for TEKKEN 8 (PC, Steam)
==========================================================================================

WHAT IT DOES
- When an Electric Wind God Fist comes out of a perfect input (f, n, df+2 on three frames in a row: the "13-frame",
  perfect EWGF), the electric spark appears on the fist with its sound.
  For Kazuya, Devil Jin, Reina, Heihachi and Jin, and on Reina's foot for her perfect Electric War God Kick (df+3).
- A slow EWGF gets no spark. A CPU or a training dummy gets it on every electric (it has no inputs to check).
- Visual only, and on your screen only: no move, frame data or network data is changed.
- No other program is needed (not T8VFX).
- Made and tested on TEKKEN 8 v3.03.02 (Steam build 26651490).

INSTALL
1. Close TEKKEN 8.
2. Open the game's folder: in Steam, right-click TEKKEN 8 > Manage > Browse local files, then open
   Polaris\Binaries\Win64  (the folder that holds Polaris-Win64-Shipping.exe).
3. Copy the files of this zip's "Win64" folder into it:
     dinput8.dll         the Ultimate ASI Loader, which loads .asi mods into the game.
                         If the folder already has a dinput8.dll (another mod installed the ASI Loader),
                         keep yours and copy only the two files below.
     MishimaSparks.asi   the mod
     MishimaSparks.ini   its settings (if you leave it out, the defaults are written at the first start)
4. Start TEKKEN 8, go to Practice with a Mishima and land a perfect EWGF.

SETTINGS (MishimaSparks.ini, next to MishimaSparks.asi)
- Saved changes apply at once, even during a match.
- The sparks: kazuya_pewgf, devil_jin_pewgf, reina_pewgf, reina_pewgk (the EWGK), heihachi_pewgf, jin_pewgf.
    <spark> = 0               switches that spark off (1 = on)
    <spark>_color = red       blue, red or gold (Devil Jin is red by default, the others blue)
    <spark>_scale = 2         size, 0.5 to 3
    <spark>_delay, _duration, _until_end, _every, _max: when and how often the spark appears (see the comments)
- enabled = 0 switches every spark off; sound = (empty) plays no sound.
- A value that cannot be used (unknown colour, not a number) is ignored: the one in force stays.

WITH T8VFX
T8VFX already shows its own spark on Kazuya's and Devil Jin's EWGF. When its T8Mods is in the game too,
MishimaSparks leaves those two to it (no double spark) and does Reina, Heihachi and Jin.
Set t8vfx_keeps_kazuya_devil_jin = 0 to show ours on Kazuya and Devil Jin as well.

ONLINE
It works in online matches (rollback included); the sparks show on your screen only.
Like any mod, using it online is at your own risk.

AFTER A TEKKEN 8 UPDATE
MishimaSparks finds what it needs in the game by itself. On a TEKKEN build it was not made on, it first checks the
game's data for a few seconds of play and shows no spark if something does not look right (safe mode).
If the sparks stop after an update, look for a newer MishimaSparks.

UNINSTALL
Delete MishimaSparks.asi (and MishimaSparks.ini, MishimaSparks.log). Delete dinput8.dll only if you copied it from
this zip and no other mod uses it (no other .asi file in the folder).

PROBLEMS
- Set log = 1 in MishimaSparks.ini and play: MishimaSparks.log (next to the .asi) says what the mod found in the
  game and why a spark showed or not. Attach it when you report a problem.
- Some antivirus programs flag .asi files or dinput8.dll (a DLL loaded into a game). Both are open source:
  MishimaSparks (link below) and the official Ultimate ASI Loader 9.7.0.

CREDITS
- Inspired by johvtsu's T8VFX and its PEWGF spark for Kazuya and Devil Jin. MishimaSparks is a separate mod: it
  contains no file or code of T8VFX / T8Mods. Not affiliated with T8VFX, johvtsu or Bandai Namco.
- Ultimate ASI Loader by ThirteenAG, MIT licence: https://github.com/ThirteenAG/Ultimate-ASI-Loader
- The effects and the sound are the game's own.

LICENCE: MIT (LICENSE.txt). Third-party licences: THIRD_PARTY_NOTICES.txt. Changes: CHANGELOG.txt.
Source: https://github.com/antoineZam/T8_VFXMods (folder native/)
