#!/usr/bin/env python3
"""Music for the bubble's menu, from a sound file you own. The result stays in your personal build: never in the repository.
  make_menu_music.py SONG "Title shown in the menu" OUT/music.dgm      needs ffmpeg with libopus
Format: "DGM1", title length (u8), title, then for each 20 ms Opus packet its length (u16, big endian) and the packet."""
import struct, subprocess, sys


def packets(ogg):
    at, part = 0, b''
    while at < len(ogg):
        assert ogg[at:at + 4] == b'OggS', 'not an Ogg file'
        n = ogg[at + 26]; sizes = ogg[at + 27:at + 27 + n]; at += 27 + n
        for s in sizes:
            part += ogg[at:at + s]; at += s
            if s < 255: yield part; part = b''


def main():
    if len(sys.argv) != 4: sys.exit(__doc__)
    ogg = subprocess.run(['ffmpeg', '-v', 'error', '-i', sys.argv[1], '-map', '0:a:0', '-map_metadata', '-1', '-ac', '2', '-ar', '48000', '-c:a', 'libopus',
                          '-b:a', '128k', '-frame_duration', '20', '-f', 'ogg', '-'], check=True, stdout=subprocess.PIPE).stdout
    sound = list(packets(ogg))[2:]  # after the two headers
    name = sys.argv[2].encode()
    assert len(name) < 64 and sound and max(map(len, sound)) <= 1500
    with open(sys.argv[3], 'wb') as f:
        f.write(b'DGM1' + bytes([len(name)]) + name + b''.join(struct.pack('>H', len(p)) + p for p in sound))
    print(f'{sys.argv[3]}: {len(sound) * .02:.1f} s')


main()
