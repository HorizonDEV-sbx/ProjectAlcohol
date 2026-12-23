# DGR Stream for PS Vita

A bubble that connects to the computer (see [`host/`](../host/README.md) or [`windows/`](../windows/README.md)) and shows the game at 960x544, 60 fps.
The VPK contains no game assets. The original art (bubble, LiveArea, start image) can be redrawn with `tools/make_livearea.py`, which uses Chrome.

- `src/core/`: encryption, protocol and discovery in portable C, shared with the computer programs.
- `src/main.c`, `video.c`, `audio.c`, `trophies.c`: hardware H.264 decoding, Opus audio, buttons, interface, trophies.

It works on a real Vita and in the Vita3K emulator.

## Building
Needs [VitaSDK](https://vitasdk.org) with the `libvita2d` and `opus` packages, and CMake.
```bash
export VITASDK=$HOME/vitasdk PATH=$HOME/vitasdk/bin:$PATH
```
```bash
cd vita && mkdir -p build && cd build && cmake .. && make
```
The result is `build/dgr_stream.vpk`. Name and art of the bubble can be changed with `-DDGR_BUBBLE_NAME` and `-DDGR_LIVEAREA_DIR`.

### Personal build with the game's pictures
`tools/make_personal_art.py <folder> <output>` makes the art from `library_hero.jpg` and `logo.png`, which Steam keeps in
`appcache/librarycache/4150720/`. Then build with `-DDGR_LIVEAREA_DIR=<output>`.
**Do not share those pictures or a VPK that contains them.**

## Installing
1. Copy the VPK to the Vita and install it with VitaShell. The app is signed as "unsafe": if it does not start, turn on
   "Enable Unsafe Homebrew" in the HENkaku settings.
2. Open DGR Stream on the computer, open the bubble and type the code shown on the computer. Only the first time.

The Vita finds the computer by itself. Hold TRIANGLE while it is searching to type a different code.
For unusual networks only, `ux0:data/DGRS00001/host.txt` with `IP port` sets a fixed address.
The app writes a log in `ux0:data/DGRS00001/log.txt`, useful when something does not start.

## Trophies (optional)
The host reads Steam's files and sends the complete list every 2 seconds: the achievements you already have arrive on connection,
then the new ones. Grades are chosen in `tools/make_trophies.py`; the console gives the platinum.
1. `tools/make_trophies.py --list` lists the icons, to be taken from Steam; `tools/make_trophies.py <icons> <cover> TROPHY.TRP` makes the package.
   The Steam folder is set at the top of the script. The package contains the game's texts and icons: personal copy only.
2. Build with `-DDGR_TROPHY_FILE=<TROPHY.TRP>`.
3. On the Vita, install the [NoTrpDrm](https://github.com/Rinnegatamante/NoTrpDrm) plugin under `*main` in `ur0:tai/config.txt`, then restart.

Without the plugin or the package the game works as before, with no trophies. Do not sync these trophies with PSN.

## Controls
| Vita | Computer |
|---|---|
| Buttons, L, R, Start, Select, D-pad | keys set in the host's configuration |
| Left stick | W A S D |
| Right stick | mouse |
| START + SELECT held for 1 s | quit, and close the game on the computer |

If the bubble is closed from the LiveArea or the console sleeps, the host sees a lost connection: it waits 5 minutes, then asks the game to close.

## Tests
`bash vita/tests/run.sh` runs the crypto (RFC vectors) and discovery tests on the computer and builds `interop`, a simulated Vita.
