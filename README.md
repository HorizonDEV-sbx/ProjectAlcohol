# ProjectAlcohol

Play your own copy of **Drunken Goddess Reflux** on a PS Vita, from its own bubble.

The bubble opens a menu; from there it finds your computer, starts the game through Steam and streams it to the Vita at 960x544, 60 fps.
Leaving closes the game. Nothing to configure on the Vita except a pairing code, typed once.

> Unofficial fan project, not affiliated with the game's developer, publisher, Sony or Valve.
> It contains **no game files**: you need your own copy on Steam and a Vita that runs homebrew.

## Features
- H.264 video and Opus audio over an encrypted UDP protocol (ChaCha20-Poly1305).
- Pairing with a 16-character code. No accounts, no IP addresses to type.
- Works at home and over the internet: the two devices find each other through the public BitTorrent DHT.
- Captures only the game window. Keys are pressed only while the game is in front.
- English (default), Italian, Spanish, French, German and Portuguese, on the Vita and on the computer.
- An icon in the menu bar or near the clock starts the game quickly. It can be turned off.
- Femme can ask you to come back with a notification of the console (optional plugin).
- Steam achievements become Vita trophies, including the ones you already have (optional).

## Parts
| Folder | What it is | Status |
|---|---|---|
| [`vita/`](vita/README.md) | the PS Vita app (C, VitaSDK) | works on a real Vita |
| [`host/`](host/README.md) | Shot Client for macOS 14+ (Swift) | works with the real game |
| [`windows/`](windows/README.md) | Shot Client for Windows 10/11 (C++) | network, video and keys tested under Wine; **not yet tried on a real PC** |
| [`tools/`](tools) | bubble art and trophy package makers | |
| [`docs/protocol.md`](docs/protocol.md) | the network protocol | |

## Getting started
1. Build the VPK ([instructions](vita/README.md#building)) and install it with VitaShell.
2. Build and open Shot Client on the computer that has the game: [macOS](host/README.md) or [Windows](windows/README.md).
3. Open the bubble and type the code shown on the computer. This is needed only once.

There are no ready-made downloads: everything is built from source.

## Good to know
- Shot Client is the program for the computer. It must be open, with the computer awake and unlocked, for the Vita to find it.
- Finding each other works on the real DHT, but playing from a network other than the home one has not been confirmed yet. Some mobile networks
  need up to a minute, or make a direct connection impossible; opening a router port (off by default) can help.
- On macOS the game itself runs through a Wine-based Steam setup that you need to have already.
- Anyone who has your pairing code can see and control the game. Keep it private.
- Do not sync the homebrew trophies with PSN.

## License
Copyright (C) 2026 HorizonDEV-sbx. DGR Stream is free software under the GNU General Public License, version 2 or (at your option) any later version:
see [LICENSE](LICENSE). It comes with no warranty. The game, its name and its pictures belong to their owners and are not covered.

## Third-party software
The Windows program links [x264](https://www.videolan.org/developers/x264.html) (GPL-2.0-or-later) and [Opus](https://opus-codec.org) (BSD).
The Vita app uses libvita2d, FreeType and Opus, and includes the [Oswald](https://github.com/googlefonts/OswaldFont) font (SIL Open Font License). Trophies need the [NoTrpDrm](https://github.com/Rinnegatamante/NoTrpDrm) plugin. Apart from the font, none of these is included here.
