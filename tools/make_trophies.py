#!/usr/bin/env python3
"""Makes the Vita trophy package from the achievements Steam keeps on this Mac. The result contains the game's texts and
icons: personal copy only, never in the repository.

  make_trophies.py --list                       icon names, one per line
  make_trophies.py ICONS_FOLDER COVER OUT.TRP   COVER: a picture of the game, for the set and the platinum trophy
"""
import hashlib, struct, subprocess, sys, tempfile
from pathlib import Path
from xml.sax.saxutils import escape

APP, COMM_ID = 4150720, "DGRS00001_00"
STEAM = Path.home() / "Applications/STranslator/.ambiente/SteamWindows.app/Contents/drive_c/Program Files (x86)/Steam"
# Steam has no grades. By position in Steam's list: rare ones and true endings gold, endings and keys silver, the others bronze.
GOLD, SILVER = {13, 14, 28, 34}, set(range(5, 13)) | {24, 29, 30, 31, 32, 33}

def parse(d, i=0):
    """Valve's binary KeyValues."""
    o = {}
    while True:
        t = d[i]; i += 1
        if t == 8: return o, i
        e = d.index(b"\0", i); k = d[i:e].decode("utf8", "replace"); i = e + 1
        if t == 0: v, i = parse(d, i)
        elif t == 1: e = d.index(b"\0", i); v = d[i:e].decode("utf8", "replace"); i = e + 1
        elif t in (2, 3, 4, 6): v = struct.unpack_from("<i", d, i)[0]; i += 4
        elif t in (7, 10): v = struct.unpack_from("<Q", d, i)[0]; i += 8
        else: raise ValueError(f"unknown type {t}")
        o[k] = v

def achievements():
    """Same order as SteamAchievements in the Mac program: statistic, then bit. Trophy number = position + 1."""
    root, _ = parse((STEAM / f"appcache/stats/UserGameStatsSchema_{APP}.bin").read_bytes())
    stats = root[str(APP)]["stats"]; out = []
    for s in sorted((k for k in stats if "bits" in stats[k]), key=int):
        for b in sorted(stats[s]["bits"], key=int): out.append(stats[s]["bits"][b]["display"])
    return out

def local(x):
    t = (x.get("italian") or x.get("english") or "") if isinstance(x, dict) else x
    return escape(" ".join(str(t).split()))

def plain(d):
    """Only the parts of a PNG that make the picture: no Exif or XMP from the converter."""
    out, i = d[:8], 8
    while i < len(d):
        n = 12 + struct.unpack_from(">I", d, i)[0]
        if d[i + 4:i + 8] in (b"IHDR", b"PLTE", b"tRNS", b"IDAT", b"IEND"): out += d[i:i + n]
        i += n
    return out

def main():
    items = achievements()
    if sys.argv[1:] == ["--list"]: return print("\n".join(a["icon"] for a in items))
    if len(sys.argv) != 4: sys.exit(__doc__)
    icons, cover, out = Path(sys.argv[1]), Path(sys.argv[2]), Path(sys.argv[3])
    def png(source, size):
        """Scaled to cover the size and cropped in the middle, with the converter that comes with macOS."""
        run = lambda *a: subprocess.run(["sips", *map(str, a)], check=True, capture_output=True, text=True).stdout
        w, h = (int(l.split()[-1]) for l in run("-g", "pixelWidth", "-g", "pixelHeight", source).splitlines()[1:])
        k = max(size[0] / w, size[1] / h)
        with tempfile.TemporaryDirectory() as t:
            f = Path(t) / "a.png"
            run("-s", "format", "png", "-z", max(size[1], round(h * k)), max(size[0], round(w * k)), source, "--out", f)
            run("-c", size[1], size[0], f)
            return plain(f.read_bytes())
    rows = [(0, "no", "P", "-1", "Ubriachi di gloria", "Hai ottenuto tutti gli altri trofei")]
    for i, a in enumerate(items, 1):
        grade = "G" if i in GOLD else "S" if i in SILVER else "B"
        rows.append((i, "yes" if str(a.get("hidden", 0)) == "1" else "no", grade, "000", local(a["name"]), local(a["desc"])))
    def sfm(texts):
        # 160 bytes in hexadecimal. NoTrpDrm skips the check, but a real Vita calls the data corrupted if the length is wrong.
        x = ["<!--Sce-Np-Trophy-Signature: " + "x" * 320 + "-->", '<trophyconf version="1.1" platform="psp2" policy="large">',
             f" <npcommid>{COMM_ID}</npcommid>", " <trophyset-version>01.00</trophyset-version>", ' <parental-level license-area="default">0</parental-level>']
        if texts: x += [" <title-name>Drunken Goddess Reflux</title-name>", " <title-detail>Gli achievement di Steam, sulla PS Vita</title-detail>"]
        for i, hidden, grade, pid, name, desc in rows:
            head = f' <trophy id="{i:03}" hidden="{hidden}" ttype="{grade}" pid="{pid}"'
            x += [head + ">", f"  <name>{name}</name>", f"  <detail>{desc}</detail>", " </trophy>"] if texts else [head + "/>"]
        return ("\n".join(x + ["</trophyconf>", ""])).encode()
    files = [("TROPCONF.SFM", sfm(False)), ("TROP.SFM", sfm(True)), ("ICON0.PNG", png(cover, (320, 176))), ("TROP000.PNG", png(cover, (240, 240)))]
    files += [(f"TROP{i:03}.PNG", png(icons / a["icon"], (240, 240))) for i, a in enumerate(items, 1)]
    at, table, body = 64 + 64 * len(files), b"", b""
    for name, data in files:
        table += name.encode().ljust(32, b"\0") + struct.pack(">QQ", at + len(body), len(data)) + bytes(16)
        body += data + bytes(-len(data) % 16)
    def header(digest): return (struct.pack(">IIQIII", 0xDCA24D00, 2, at + len(body), len(files), 64, 0) + digest).ljust(64, b"\0")
    digest = hashlib.sha1(header(bytes(20)) + table + body).digest()
    out.parent.mkdir(parents=True, exist_ok=True); out.write_bytes(header(digest) + table + body)
    n = {g: sum(r[2] == g for r in rows) for g in "PGSB"}
    print(f"{out}: {len(rows)} trophies {n}, {out.stat().st_size // 1024} KB")

main()
