#!/usr/bin/env python3
"""Music for the bubble's menu, from a sound file you own. The result stays in your personal build: never in the repository.
  make_menu_music.py SONG "Title shown in the menu" OUT/music.dgm      needs ffmpeg with libopus
Format: "DGM1", title length (u8), title, then for each 20 ms Opus packet its length (u16, big endian) and the packet."""
import array, struct, subprocess, sys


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
    ff = ['ffmpeg', '-v', 'error']; raw = ['-ac', '2', '-ar', '48000', '-f', 's16le']
    pcm = array.array('h', subprocess.run(ff + ['-i', sys.argv[1], '-map', '0:a:0'] + raw + ['-'], check=True, stdout=subprocess.PIPE).stdout)
    # The song repeats without a gap: no silence at the ends, a whole number of packets, and the encoder hears the beginning again after
    # the end. The first packet, where the encoder is still starting, is replaced by the one that follows the end.
    loud = [i for i in range(0, len(pcm), 2) if abs(pcm[i]) > 300 or abs(pcm[i + 1]) > 300]
    pcm = pcm[loud[0]:loud[-1] + 2]; count = len(pcm) // 1920; pcm = pcm[:count * 1920]
    ogg = subprocess.run(ff + raw + ['-i', '-', '-map_metadata', '-1', '-c:a', 'libopus', '-b:a', '128k', '-frame_duration', '20', '-f', 'ogg', '-'],
                         input=(pcm + pcm[:96000]).tobytes(), check=True, stdout=subprocess.PIPE).stdout
    sound = list(packets(ogg))[3:3 + count]  # after the two headers and the first packet
    name = sys.argv[2].encode()
    assert len(name) < 64 and sound and max(map(len, sound)) <= 1500
    with open(sys.argv[3], 'wb') as f:
        f.write(b'DGM1' + bytes([len(name)]) + name + b''.join(struct.pack('>H', len(p)) + p for p in sound))
    print(f'{sys.argv[3]}: {len(sound) * .02:.1f} s')


main()
