# T8_VFXMods: MishimaSparks for TEKKEN 8

The electric spark on **perfect EWGFs** (f, n, df+2 on three frames in a row) for every Mishima in TEKKEN 8 (PC,
Steam): Kazuya, Devil Jin, Reina, Heihachi and Jin, plus Reina's perfect Electric War God Kick on her foot. A slow
EWGF gets no spark. Visual only, on your screen only. No other program needed.

This repository is **not T8VFX** and is not affiliated with johvtsu, T8VFX or Bandai Namco. Its history starts from
T8VFX's public repository (a README only); johvtsu's T8VFX and its PEWGF spark for Kazuya and Devil Jin inspired this
mod, which contains no file or code of T8VFX / T8Mods.

## MishimaSparks: [`native/`](native/)
Our own mod: `MishimaSparks.asi`, loaded by the Ultimate ASI Loader (`dinput8.dll`, ThirteenAG, MIT).
- **Players**: download the release zip, then follow its README ([`native/release/README.txt`](native/release/README.txt)):
  copy three files into `TEKKEN 8\Polaris\Binaries\Win64`. Settings in `MishimaSparks.ini` (on / off, blue / red /
  gold, size, timing per spark), applied when saved.
- **Development**: [`native/README.md`](native/README.md): how it finds the game, the tests, `build.bat package`.
- Version 0.5.0 (beta), made on TEKKEN 8 v3.03.02. Works with or without T8VFX (with it, Kazuya and Devil Jin are
  left to T8VFX's own spark) and online (at your own risk, like any mod).

## mishima-pewgf: [`mishima-pewgf/`](mishima-pewgf/) (earlier, not maintained)
The first version: spark rules and a binary patch for T8VFX's T8Mods 2.2.32. It needs T8VFX, breaks when T8Mods is
updated, and is kept for its tools (`probe.py` reads the moves and inputs of a running TEKKEN 8). Use MishimaSparks.

## Licence
MIT ([`LICENSE`](LICENSE)). The Ultimate ASI Loader shipped in the release zip is MIT-licensed by ThirteenAG.
