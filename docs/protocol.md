# Host-Vita protocol (version 1)

UDP, default port 47620, big-endian integers. The host is the Mac (`host/Sources/DGRCore`) or the Windows PC (`windows/src/server.cpp`).

## Packet
16-byte header: magic `DG` (2), version (1), type (1), session (4), sequence (8).
Then the content, encrypted with ChaCha20-Poly1305 (IETF), and a 16-byte tag. The header is authenticated. Nonce: 4 zero bytes + sequence.

## Pairing
The host creates a code of 16 symbols (15 random, 75 bits, plus a check symbol; no I, L, O, U). It is typed once on the Vita.
Both sides derive the same 32-byte key from it (`pairing.key`): HMAC-SHA256 repeated 20001 times.
Neither the code nor the key ever travels over the network.

1. `HELLO` (1): header, client salt (16), content encrypted with HKDF-SHA256(psk, saltC, "dgr hello").
2. `HELLO_ACK` (2): header with the session ID, server salt (16), key HKDF(psk, saltC+saltS, "dgr ack").
3. Session keys: HKDF(psk, saltC+saltS, "dgr c2s" / "dgr s2c").

The session starts only after the first valid packet with the new keys, so a HELLO replayed by someone else starts nothing.
Packets already seen are dropped.

## Finding each other
The Vita knows no addresses. It sends `HELLO` to every possible place and keeps the first one that answers with the right key:
1. **Same network:** broadcast on port 47620.
2. **Internet:** the public BitTorrent DHT (BEP 5), with no servers of ours and no accounts. Host and Vita announce themselves under two
   20-byte numbers, HKDF(key, "dgr find host" / "dgr find vita"), and look for each other's. The packets leave from the same port as
   the stream, so the published address is the reachable one.
3. When the host sees the Vita, it sends it an empty packet (type 0), so that the home router lets the Vita's packets in.

The code is shared by all programs: `vita/src/core/finder.c`. The DHT sees the public IP address under a random-looking number, not what it is for.
Anyone can write to the DHT: addresses found there count only after an answer with the key, and the host sends them a few empty packets at most.
Fake nodes copy the number being looked for, to swallow announcements: nodes suspiciously close to it are ignored, and so are several nodes of the
same /24 network. The host says it is ready only after reading its own address back from the DHT twice.
Some networks, mobile ones above all, change port for every destination. The Vita then opens 48 more sockets, and a host that sees one address with
three or more ports sends it 120 small packets a second, for 45 seconds, to ports nearby and at random, until one meets an open socket.

**Limit:** if the Vita's network changes port for each destination (some mobile networks), a direct connection is impossible
unless a port is opened on the router (`openRouterPort`). If the host is behind the provider's NAT too, that is not enough.

## Messages
V = Vita, H = host.

| Type | Direction | Content |
|---|---|---|
| 3 PING / 19 PONG | V→H / H→V | free; a ping every 200 ms, disconnected after 3 s of silence |
| 4 INPUT | V→H | buttons u32, then leftX, leftY, rightX, rightY (i8); complete state, to be repeated |
| 5 KEYFRAME | V→H | request after a loss |
| 6 BYE | V→H | bubble closed: the host asks the game to close |
| 16 VIDEO | H→V | frame u32, index u16, total u16, flags u8 (1 = keyframe), 3 reserved, time u64 µs, H.264 Annex B |
| 17 AUDIO | H→V | one Opus packet, 48 kHz stereo, 20 ms |
| 18 STATUS | H→V | code u8 + UTF-8 text |
| 20 TROPHIES | H→V | u64: bit n = trophy n unlocked; complete list every 2 s |

Button bits: up, down, left, right, cross, circle, square, triangle, L, R, Start, Select.
Status codes: 1 starting, 2 waiting for the window, 3 streaming, 4 launch disabled, 5 permission missing, 6 error.
A text made of `#` and a number is an entry of `vita/src/core/text.inc`: the Vita shows it in its own language.
