# Shot Client for macOS

Finds or starts the game, captures **only its window** and streams it to the Vita. Contains no game assets. Needs macOS 14 or later.

## App
`./build_app.sh [picture]` makes `build/pacchetto/Shot Client.app`, to be dragged into Applications; the picture becomes its icon.
Open = streaming available (at home and over the internet), quit = off. It shows the code, the state and the permissions.
It shares its configuration with the `dgr-host` command, so use only one of the two at a time.

- It is signed for this Mac only: after each update macOS asks for the permissions again. `SIGN=<certificate>` uses your own certificate.
- A permission that looks active but does not work belongs to an older build: remove it from the list with − and give it again.
- "Start the game when I start streaming" opens a Wine-based Steam installation, then the game. The default commands expect STranslator in
  `~/Applications`; change `launch` in the configuration for any other setup.
- The icon in the menu bar starts the game or brings it to the front, even with the automatic start off. While it is there, closing the window
  leaves streaming on. It can be turned off in the window, where the language is chosen too.
- Closing the bubble closes the game only if the app started it.
- A locked Mac gives neither picture nor keys, and the Vita says so. "Keep the computer unlocked" keeps the screen on while the app is open.

## Permissions
Screen Recording for the picture, Accessibility for the controls. `dgr-host --permissions` shows their state.
Keys are pressed only while the streamed window is in front.

## Building and testing
```bash
swift build -c release
```
```bash
swift test
```
`dgr-host --synthetic` streams generated pictures, `dgr-testpattern` opens a test window, `dgr-testclient` simulates the Vita.
`python3 Tests/internet.py .build/release/dgr-host $TMPDIR/dgr-vita-tests/interop` (after `vita/tests/run.sh`) tests discovery inside the Mac.

## Configuration
`~/Library/Application Support/DGRStream/` is created at the first start:
- `config.json`: see `config.example.json`. Keep every entry.
- `log.txt`: what the app did since it was opened; `log.txt.old` is the time before.
- `pairing.code` and `pairing.key`: the code to type on the Vita and the key derived from it. Secret.

While `launchEnabled` is `false` the program **never starts the game**.

## Playing over the internet from the command line
`avvia.command` (or `avvia-prova.command`, with generated pictures) shows the code and waits for the Vita.
- `dgr-host --code` shows the code; `--new-code` makes a new one and unpairs the previous Vita.
- `--internet` (or `"internet": true`) makes the Mac findable: see [the protocol](../docs/protocol.md#finding-each-other).
- `--open-router-port` (or `"openRouterPort": true`) asks the router (UPnP) to open UDP port 47620 while the program runs. Off by default:
  needed only if the Vita's network does not allow a direct connection.

## Measurements (Mac with M4, both ends on the same computer, release build)
| Test | fps | Capture→decode delay p50 / p99 |
|---|---|---|
| Generated pictures | 62 (60 at the source, start included) | 4.7 / 6.7 ms |
| Generated pictures, 2% packets lost | 58 | 5.6 / 7.3 ms |
| Test window | 59 | 5.9 / 8.4 ms |

They leave out Wi-Fi, the Vita's decoder and screen, and the real game.
