# Shot Client for Windows

Does the same as the Mac app with the same Vita bubble: starts the game through Steam, sends video and audio, receives the buttons and unlocks the trophies.
A single `.exe`, nothing to install. Needs 64-bit Windows 10 (version 1903 or later) or Windows 11.

## Using it
1. Open `Shot Client.exe`. It is not signed, so SmartScreen may warn about it. Allow it on private networks when the firewall asks.
2. Type the code on the Vita, or choose "Use a code I have" to reuse the code of another computer. In that case keep Shot Client open
   on one computer at a time.
3. With Steam open and the game installed, open the bubble.

The icon near the clock starts the game or brings it to the front. While it is there, closing the window leaves streaming on: quit from the icon.
It can be turned off in the window, where the language is chosen too.

Settings, code and `log.txt` are in `%LOCALAPPDATA%\DGRStream`. The keys can be changed in `config.ini`.

## Building from a Mac
```bash
brew install mingw-w64 nasm
```
```bash
./deps.sh
```
```bash
./build.sh
```
The icon is drawn by `host/App/icon.swift`. `deps.sh` downloads and builds x264 and Opus, at fixed versions.

## How it works
| File | What it does |
|---|---|
| `server.cpp` | protocol, pairing, discovery (`vita/src/core` is shared with Mac and Vita) |
| `capture.cpp` | the game window only (Windows Graphics Capture), shrunk to 960x544 by the graphics card; fallback: copy of the screen |
| `encode.cpp` | low-latency x264 with a **single** reference picture, Opus |
| `sound.cpp` | the game's sound only (Windows 10 2004 or later), otherwise the whole PC's |
| `control.cpp` | start, keys, closing. Keys are sent only while the game is in front |
| `steam.cpp` | finds Steam and reads the achievements, never writes |
| `router.cpp` | optional UPnP port, off by default |

## Tests
Under Wine: `--dir`, `--synthetic` (generated pictures) and `--routers`, with `vita/tests/interop` as the Vita. `tests/fakegame.cpp` stands in for the game
and writes down the keys it receives.

Tested this way: network, video stream, trophies, keys, window, languages.
**Still to be tried on a real PC:** window capture, shrinking on the graphics card, sound, start through Steam, the icon near the clock.

## Licences
x264 is GPL-2.0-or-later: whoever receives the program must be able to get the source too. Opus is BSD.
