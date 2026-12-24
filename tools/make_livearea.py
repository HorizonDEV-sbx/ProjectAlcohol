#!/usr/bin/env python3
"""Draws the bubble art from scratch (no game assets) as 8-bit palette PNGs, the format the Vita wants.
make_livearea.py [output folder]
The drawings are SVG, turned into pixels by Chrome (CHROME: its path); the rest is the standard library."""
import math, os, random, struct, subprocess, sys, tempfile, zlib

CHROME = os.environ.get('CHROME', '/Applications/Google Chrome.app/Contents/MacOS/Google Chrome')
DEFS = '''<defs>
<radialGradient id="night" cx=".5" cy=".42" r=".8"><stop offset="0" stop-color="#6a1b5c"/><stop offset=".5" stop-color="#34103f"/><stop offset="1" stop-color="#120619"/></radialGradient>
<linearGradient id="gold" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="#fff0c0"/><stop offset=".5" stop-color="#e5b75c"/><stop offset="1" stop-color="#a86f2a"/></linearGradient>
<linearGradient id="wine" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="#ff6f91"/><stop offset="1" stop-color="#9c1450"/></linearGradient>
</defs>'''


def rays(cx, cy, r0, r1, n, opacity):
    d = ''
    for i in range(n):
        a, h = 2 * math.pi * i / n, math.pi / n / 2
        p = [(r0, a - h), (r1, a - h), (r1, a + h), (r0, a + h)]
        d += 'M' + 'L'.join(f'{cx + r * math.sin(b):.1f} {cy - r * math.cos(b):.1f}' for r, b in p) + 'Z'
    return f'<path d="{d}" fill="#ffd98a" opacity="{opacity}"/>'


def laurel(cx, cy, r, leaf, n=9, a0=200, a1=325):
    """Two branches, open at the top, around (cx, cy)."""
    s = ''
    for side in (1, -1):
        b = ''
        for i in range(n):
            a = math.radians(a0 + (a1 - a0) * i / (n - 1))
            x, y, k = r * math.sin(a), -r * math.cos(a), leaf * (1 - .35 * i / n)
            for turn in (-28, 28):
                b += (f'<path transform="translate({x:.1f} {y:.1f}) rotate({math.degrees(a) + turn:.1f}) scale({k:.2f})" '
                      'd="M0 0C.45-.35 .45-.85 0-1.25C-.45-.85-.45-.35 0 0Z"/>')
        p0, p1 = ((r * math.sin(math.radians(a)), -r * math.cos(math.radians(a))) for a in (a0 - 8, a1))
        b += (f'<path d="M{p0[0]:.1f} {p0[1]:.1f}A{r} {r} 0 0 1 {p1[0]:.1f} {p1[1]:.1f}" fill="none" '
              f'stroke="#e5b75c" stroke-width="{leaf * .12:.1f}"/>')
        s += f'<g transform="translate({cx} {cy}) scale({side} 1)" fill="url(#gold)">{b}</g>'
    return s


def glass(cx, cy, k, tilt=12):
    """A tilted coupe: the drink stays level, and some of it leaps out."""
    return f'''<g transform="translate({cx} {cy}) scale({k}) rotate({tilt})">
<clipPath id="bowl{cx}"><path d="M-33-30C-32-4-16 8 0 8C16 8 32-4 33-30Z"/></clipPath>
<path d="M-33-30C-32-4-16 8 0 8C16 8 32-4 33-30Z" fill="#fff" opacity=".16"/>
<g clip-path="url(#bowl{cx})"><path transform="rotate({-tilt})" d="M-60-17Q-30-22 0-17T60-17V40H-60Z" fill="url(#wine)"/>
<path transform="rotate({-tilt})" d="M-60-17Q-30-22 0-17T60-17" stroke="#ffc2cf" stroke-width="2.4" fill="none"/></g>
<path d="M-33-30C-32-4-16 8 0 8C16 8 32-4 33-30" fill="none" stroke="url(#gold)" stroke-width="4" stroke-linecap="round"/>
<path d="M-24-22C-22-10-17-4-10 0" fill="none" stroke="#fff" stroke-width="2.4" stroke-linecap="round" opacity=".7"/>
<path d="M-2.4 8H2.4L3 36C8 39 18 40 20 43.500H-20C-18 40-8 39-3 36Z" fill="url(#gold)"/>
<g fill="url(#wine)"><path transform="translate(40 -40) rotate(-140)" d="M0-10C2-5 5.500-2 5.500 2A5.500 5.500 0 0 1-5.500 2C-5.500-2-2-5 0-10Z"/><circle cx="30" cy="-49" r="3.400"/><circle cx="46" cy="-54" r="2.300"/></g></g>'''


def title(cx, y, size):
    font = 'font-family="Didot, Bodoni 72, Georgia, serif" text-anchor="middle"'
    return (f'<text x="{cx}" y="{y}" {font} font-size="{size}" fill="url(#gold)">Drunken Goddess</text>'
            f'<text x="{cx + size * .25}" y="{y + size * .72:.0f}" {font} font-size="{size * .5}" letter-spacing="{size * .5}" fill="#ff9db3">REFLUX</text>')


def liquid(w, h, top, seed):
    rnd, s = random.Random(seed), ''
    for i, (dy, o) in enumerate(((0, .45), (22, .6), (48, 1))):
        y, q = top + dy, w / 4
        d = f'M{-q * (i % 2) * .8:.0f} {y}q{q / 2:.0f} -26 {q:.0f} 0' + f't{q:.0f} 0' * 5 + f'V{h}H-{q:.0f}Z'
        s += f'<path d="{d}" fill="url(#wine)" opacity="{o}"/>'
    for _ in range(38):
        x, y, r = rnd.uniform(0, w), rnd.uniform(top - 30, h), rnd.uniform(1.5, 6)
        s += f'<circle cx="{x:.0f}" cy="{y:.0f}" r="{r:.1f}" fill="#ffd3dc" fill-opacity=".2" stroke="#ffd3dc" stroke-opacity=".6"/>'
    return s


def icon():
    return (128, 128, '<rect width="128" height="128" fill="url(#night)"/>' + rays(64, 64, 0, 100, 16, .1)
            + laurel(64, 64, 45, 13, 8) + glass(62, 68, .82))


def background():
    # The system puts the start image at x 280-560, y 136-294: that part stays calm.
    return (840, 500, '<rect width="840" height="500" fill="url(#night)"/>' + rays(420, 215, 0, 700, 28, .07)
            + laurel(420, 215, 215, 40, 10, 205, 291) + liquid(840, 500, 400, 4) + title(420, 62, 50))


def startup():
    # The system writes its "Start" label low in the middle.
    return (280, 158, '<rect width="280" height="158" fill="url(#night)"/>' + rays(140, 62, 0, 220, 20, .12)
            + glass(138, 66, 1.05) + '<rect x="3" y="3" width="274" height="152" rx="8" fill="none" stroke="url(#gold)" stroke-width="2.500"/>')


def splash():
    return (960, 544, '<rect width="960" height="544" fill="url(#night)"/>' + rays(480, 205, 0, 800, 28, .07)
            + laurel(480, 205, 138, 34, 9) + glass(476, 216, 2.4) + title(480, 430, 58))


def pixels(w, h, body, tmp):
    """The drawing as rows of (r, g, b), from the PNG that Chrome writes."""
    page, shot = os.path.join(tmp, 'a.html'), os.path.join(tmp, 'a.png')
    with open(page, 'w') as f:
        f.write(f'<!DOCTYPE html><body style="margin:0;overflow:hidden"><svg xmlns="http://www.w3.org/2000/svg" width="{w}" height="{h}" style="display:block">{DEFS}{body}</svg>')
    subprocess.run([CHROME, '--headless', '--disable-gpu', '--hide-scrollbars', '--force-device-scale-factor=1',
                    f'--user-data-dir={tmp}/profile', f'--window-size={w},{max(h, 600)}', f'--screenshot={shot}', 'file://' + page],
                   check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=60)
    data, pos, idat = open(shot, 'rb').read(), 8, b''
    os.remove(shot)
    while pos < len(data):
        n, kind = struct.unpack('>I4s', data[pos:pos + 8])
        if kind == b'IHDR': pw, _, depth, colour = struct.unpack('>IIBB', data[pos + 8:pos + 18])
        if kind == b'IDAT': idat += data[pos + 8:pos + 8 + n]
        pos += 12 + n
    assert depth == 8 and colour in (2, 6) and pw >= w
    b, raw = {2: 3, 6: 4}[colour], zlib.decompress(idat)
    rows, prev, size = [], bytearray(pw * b), pw * b
    for y in range(h):
        kind, row = raw[y * (size + 1)], bytearray(raw[y * (size + 1) + 1:(y + 1) * (size + 1)])
        for i in range(size):
            left, up, corner = (row[i - b] if i >= b else 0), prev[i], (prev[i - b] if i >= b else 0)
            if kind == 1: add = left
            elif kind == 2: add = up
            elif kind == 3: add = (left + up) // 2
            elif kind == 4: add = min((abs(up - corner), 0, left), (abs(left - corner), 1, up), (abs(left + up - 2 * corner), 2, corner))[2]
            else: break
            row[i] = (row[i] + add) & 255
        rows.append([tuple(row[x * b:x * b + 3]) for x in range(w)])
        prev = row
    return rows


def palette(rows):
    """Median cut, 256 colours."""
    count = {}
    for row in rows:
        for c in row: count[c] = count.get(c, 0) + 1
    def box(cs):
        spans = [max(c[i] for c in cs) - min(c[i] for c in cs) for i in range(3)]
        return max(spans) * sum(count[c] for c in cs) ** .4, spans.index(max(spans)), cs
    boxes = [box(list(count))]
    while len(boxes) < 256:
        boxes.sort(key=lambda b: b[0])
        score, axis, cs = boxes.pop()
        if score == 0: boxes.append((score, axis, cs)); break
        cs.sort(key=lambda c: c[axis])
        half, n, cut = sum(count[c] for c in cs) / 2, 0, 1
        for i, c in enumerate(cs[:-1]):
            n += count[c]; cut = i + 1
            if n >= half: break
        boxes += [box(cs[:cut]), box(cs[cut:])]
    out = []
    for _, _, cs in boxes:
        n = sum(count[c] for c in cs)
        out.append(tuple(round(sum(c[i] * count[c] for c in cs) / n) for i in range(3)))
    return out


def save(path, drawing, tmp):
    w, h, body = drawing
    rows = pixels(w, h, body, tmp)
    colours, near, lines = palette(rows), {}, []
    below = [[0.0] * 3 for _ in range(w + 2)]
    for row in rows:                                     # Floyd-Steinberg, so that the gradients show no bands
        here, below, line = below, [[0.0] * 3 for _ in range(w + 2)], bytearray(1)
        for x, c in enumerate(row):
            want = [min(255, max(0, c[i] + here[x + 1][i])) for i in range(3)]
            key = tuple(int(v) >> 1 for v in want)
            if key not in near:
                near[key] = min(range(len(colours)), key=lambda k: sum((colours[k][i] - want[i]) ** 2 for i in range(3)))
            line.append(near[key])
            for i in range(3):
                e = (want[i] - colours[near[key]][i]) * .8
                here[x + 2][i] += e * 7 / 16; below[x][i] += e * 3 / 16; below[x + 1][i] += e * 5 / 16; below[x + 2][i] += e / 16
        lines.append(bytes(line))
    chunk = lambda t, d: struct.pack('>I', len(d)) + t + d + struct.pack('>I', zlib.crc32(t + d))
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, 'wb') as f:
        f.write(b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 3, 0, 0, 0)) + chunk(b'PLTE', b''.join(map(bytes, colours)))
                + chunk(b'IDAT', zlib.compress(b''.join(lines), 9)) + chunk(b'IEND', b''))


def save_button(path, size=120):
    """The quick start button: dark glass that lets the background through, a thin pink border with four studs, a bolt shaded like a neon sign."""
    bolt = [(.565, .23), (.335, .545), (.475, .545), (.435, .77), (.665, .44), (.525, .44)]
    border, glass, edge = (255, 92, 143), (20, 6, 28), (92, 20, 58)

    def inside(x, y):
        hit = False
        for (x0, y0), (x1, y1) in zip(bolt, bolt[1:] + bolt[:1]):
            if (y0 > y) != (y1 > y) and x < (x1 - x0) * (y - y0) / (y1 - y0) + x0: hit = not hit
        return hit

    def point(x, y):
        """Colour and opacity of one point of the drawing."""
        u, v = x - .5, y - .5
        r = math.hypot(u, v)
        if min(abs(u) + abs(abs(v) - .452), abs(v) + abs(abs(u) - .452)) < .042: return border, 1
        if .438 < r < .458: return border, 1
        if .400 < r < .408: return edge, .9
        if r >= .448: return border, 0
        if inside(x, y):
            t = (y - .23) / .54
            return tuple(a + (b - a) * t for a, b in zip((255, 176, 205), (214, 38, 100))), 1
        return glass, .62
    fine, rows = 5, []
    for y in range(size):
        for x in range(size):
            c, total = [0, 0, 0], 0
            for i in range(fine * fine):
                colour, a = point((x + (i % fine + .5) / fine) / size, (y + (i // fine + .5) / fine) / size)
                total += a
                for k in range(3): c[k] += colour[k] * a
            rows.append(tuple(v / total for v in c) + (total / fine ** 2 * 255,) if total else (0, 0, 0, 0))
    # Colours in coarser and coarser steps, until 256 are enough.
    for step in range(4, 64):
        near = [tuple(min(255, round(v / step) * step) for v in c) for c in rows]
        colours = sorted(set(near))
        if len(colours) <= 256: break
    index = {c: i for i, c in enumerate(colours)}
    lines = b''.join(b'\0' + bytes(index[c] for c in near[y * size:(y + 1) * size]) for y in range(size))
    chunk = lambda t, d: struct.pack('>I', len(d)) + t + d + struct.pack('>I', zlib.crc32(t + d))
    with open(path, 'wb') as f:
        f.write(b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', size, size, 8, 3, 0, 0, 0))
                + chunk(b'PLTE', b''.join(bytes(c[:3]) for c in colours)) + chunk(b'tRNS', bytes(c[3] for c in colours))
                + chunk(b'IDAT', zlib.compress(lines, 9)) + chunk(b'IEND', b''))
    return len(colours), step


if __name__ == '__main__':
    out = sys.argv[1] if len(sys.argv) > 1 else os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'vita', 'sce_sys')
    with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as tmp:
        for name, draw in (('icon0', icon), ('pic0', splash), ('livearea/contents/bg', background), ('livearea/contents/startup', startup)):
            save(os.path.join(out, name + '.png'), draw(), tmp)
    save_button(os.path.join(out, 'livearea/contents/quick.png'))
    print('written to', os.path.abspath(out))
