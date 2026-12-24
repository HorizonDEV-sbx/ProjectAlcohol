# DGR Stream for PS Vita

A bubble that connects to the computer (see [`host/`](../host/README.md) or [`windows/`](../windows/README.md)) and shows the game at 960x544, 60 fps.
The VPK contains no game assets. The original art (bubble, LiveArea, start image) can be redrawn with `tools/make_livearea.py`, which uses Chrome.

- `src/core/`: encryption, protocol and discovery in portable C, shared with the computer programs.
- `src/main.c`, `video.c`, `audio.c`, `trophies.c`: hardware H.264 decoding, Opus audio, buttons, trophies.
- `src/core/text.inc`: every text of the Vita and computer apps, in all the languages.
- `src/menu.c`: the menu shown when the bubble opens, and its options. Pictures and font are in `menu/`.

It works on a real Vita and in the Vita3K emulator.

## Menu
- **Start streaming**: only now the Vita looks for the computer and the game starts. START + SELECT held for 1 s comes back here.
- **Options**: language (English at first), menu music and its volume, computer (found automatically, or the address in `host.txt`), another pairing code, statistics on screen,
  messages from Femme.
  Saved in `ux0:data/DGRS00001/settings.txt`.
- **Quit**.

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
`tools/make_menu_art.py <output> <folder>` makes the menu's pictures from the same two files, and `tools/make_menu_music.py <song> "<title>" <output>/music.dgm`
turns a song you own into the menu's music (the repository has none). Build with `-DDGR_MENU_DIR=<output>`.
**Do not share those pictures, the music or a VPK that contains them.**

## Installing
1. Copy the VPK to the Vita and install it with VitaShell. The app is signed as "unsafe": if it does not start, turn on
   "Enable Unsafe Homebrew" in the HENkaku settings.
2. Open Shot Client on the computer, open the bubble and type the code shown on the computer. Only the first time.

The Vita finds the computer by itself. To type a different code use Options, or hold TRIANGLE while it is searching.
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

## Quick start
The round button with a bolt, on the right, in the LiveArea opens the bubble and goes straight to the game, without the menu. "Quick start in the LiveArea" in the options
takes it away and brings it back.

## Messages from Femme (optional)
With the bubble closed, Femme now and then asks you to come back, with a notification of the console. The lines are original, written for this project.
They come after 1, 3, 5 and 7 days away, then every three days, then once a week: one a day at most, between 12 and 23, with the console on.
The notification has the icon of the bubble and opens it on firmware 3.60 and 3.65; on others it has the icon of the system.
They need a small plugin; without it nothing else changes. "Messages from Femme" in the options turns them off.
1. `vita/plugin/build.sh` makes `build/plugin/dgr_femme.suprx`. Copy it to `ur0:tai/`.
2. Keep a copy of `ur0:tai/config.txt`, add the two lines `*main` and `ur0:tai/dgr_femme.suprx` at its end, open the bubble once, then restart the console.

To try it at once, put an empty `femme-try.txt` in `ux0:data/DGRS00001/`: a message comes about a minute after the restart.
`femme-state.txt` there says how the last one went: `I` sent with the icon of the bubble, `K` sent as an ordinary notification, `E` refused by the system, `S` never came back. After an `S` the plugin stays quiet until
the file is deleted. If the Home screen does not start, hold L while switching on: plugins are not loaded, and the two lines can be removed.

## Controls
| Vita | Computer |
|---|---|
| Buttons, L, R, Start, Select, D-pad | keys set in the host's configuration |
| Left stick | W A S D |
| Right stick | mouse |
| START + SELECT held for 1 s | back to the menu, and close the game on the computer |

If the bubble is closed from the LiveArea or the console sleeps, the host sees a lost connection: it waits 5 minutes, then asks the game to close.

## Tests
With `-DDGR_TEST_KEYS=ON` the buttons come from `ux0:data/DGRS00001/test-keys.txt` (see `src/menu.h`), for the emulator.
`bash vita/tests/run.sh` runs the crypto (RFC vectors), discovery and plugin tests on the computer and builds `interop`, a simulated Vita.
