#!/usr/bin/env python3
"""Pictures of the bubble's own menu: menu/bg.png (984x560, drifts slowly behind the buttons) and menu/title.png (transparent).
  make_menu_art.py <output folder>                                      original art, no game assets
  make_menu_art.py <output folder> <folder with library_hero.jpg and logo.png>   personal build only: keep the output out of the repository
"""
import base64, os, pathlib, subprocess, sys, tempfile
import make_livearea as art

# The word added to the title, drawn to match its letters.
V='M14 0H47V7Q39 9 41 18L53 82L64 18Q65 9 57 7V0H86V7Q76 9 74 18L54 122H43L24 18Q22 9 14 7Z M27 20C16 2-16-2-24 18C-31 38-8 52 2 38C8 28-2 18-9 25C-14 12 8 6 25 26Z'
I='M0 0H36V7Q27 9 27 17V103Q27 111 36 113V120H0V113Q9 111 9 103V17Q9 9 0 7Z'
T='M1 0H69L73 36H67Q63 13 49 11H45V103Q45 111 55 113V120H17V113Q26 111 26 103V11H21Q8 13 4 36H-3Z'
A='M30-3H45L68 103Q70 111 78 113V120H42V113Q50 111 49 103L45 84H22L18 103Q17 111 26 113V120H-5V113Q5 111 8 103ZM34 28L24 74H43Z'
def title(P):
    d=''.join(f'<path transform="translate({x} {y})" d="{p}"/>' for p,x,y in ((V,0,4),(I,90,2),(T,134,0),(A,206,-3)))
    lay=''.join(f'<g transform="translate({k*.75:.2f} {k:.2f})">{d}</g>' for k in range(9,0,-1))
    return f'''<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 760 360"><defs><linearGradient id="p" gradientUnits="userSpaceOnUse" x1="0" y1="0" x2="0" y2="122"><stop stop-color="#ee1762"/><stop offset=".45" stop-color="#f0487f"/><stop offset=".75" stop-color="#d47bb0"/><stop offset="1" stop-color="#a9a2d6"/></linearGradient>
<pattern id="s" width="4" height="3" patternUnits="userSpaceOnUse"><rect width="4" height="3" fill="#3d0826"/><rect width="4" height="1" fill="#8d1a50"/></pattern><filter id="b" x="-20%" y="-20%" width="140%" height="150%"><feGaussianBlur stdDeviation="5"/></filter></defs>
<image id="lg" href="data:image/png;base64,{base64.b64encode(open(P, "rb").read()).decode()}" width="640" height="360"/><clipPath id="ct"><polygon points="435.0,62.5 490.0,80.0 535.0,90.0 560.0,75.0 602.5,75.0 602.5,142.5 576.2,141.2 577.5,120.5 562.5,107.8 541.2,107.8 536.2,113.0 525.0,115.0 490.0,107.5 465.0,102.0 440.0,96.2"/></clipPath><clipPath id="cc"><polygon points="500.0,241.2 517.5,241.2 540.0,235.5 588.8,233.0 596.2,267.5 596.2,305.0 587.5,342.5 567.5,342.5 535.0,333.8 512.5,322.5 497.5,307.5 486.2,280.0 481.2,255.0"/></clipPath><clipPath id="cb"><polygon points="257.5,289.5 383.8,289.5 383.8,322.5 257.5,322.5"/></clipPath>
<g transform="translate(145 0)"><use href="#lg" clip-path="url(#cc)"/></g>
<g transform="translate(248 138) scale(.8)"><use href="#lg" clip-path="url(#ct)"/></g>
<g transform="translate(352 41) scale(.9)"><use href="#lg" clip-path="url(#cb)"/></g>
<path d="M506 238Q512 226 540 226L600 231Q650 230 692 224L716 230L718 252L704 270L694 300Q650 312 590 311L520 309Q500 300 502 270Z" fill="#000"/>
<g transform="translate(522 229) rotate(2) scale(.56)"><g filter="url(#b)" fill="#000" stroke="#000" stroke-width="20" stroke-linejoin="round" opacity=".85">{d}</g><g fill="#050206" stroke="#050206" stroke-width="17" stroke-linejoin="round"><g transform="translate(4 5)">{d}</g></g>
<g fill="#050206" stroke="#a02260" stroke-width="2.4" transform="translate(6.75 9)">{d}</g><g fill="url(#s)">{lay}</g><g fill="#1a0410" stroke="#1a0410" stroke-width="3">{d}</g><g fill="url(#p)" fill-rule="evenodd">{d}</g></g>
</svg>'''


def shot(path, w, h, svg, tmp):
    page = os.path.join(tmp, 'm.html')
    pathlib.Path(page).write_text(f'<!DOCTYPE html><body style="margin:0;overflow:hidden">{svg}')
    subprocess.run([art.CHROME, '--headless', '--disable-gpu', '--hide-scrollbars', '--force-device-scale-factor=1', '--default-background-color=00000000',
                    f'--user-data-dir={tmp}/profile', f'--window-size={w},{h}', f'--screenshot={path}', 'file://' + page],
                   check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=60)


def picture(w, h, inside):
    return f'<svg xmlns="http://www.w3.org/2000/svg" width="{w}" height="{h}" style="display:block">{art.DEFS}{inside}</svg>'


SHADE = '''<defs><linearGradient id="side"><stop stop-color="#0b0212" stop-opacity=".96"/><stop offset=".26" stop-color="#0b0212" stop-opacity=".85"/>
<stop offset=".48" stop-color="#0b0212" stop-opacity=".33"/><stop offset=".62" stop-color="#0b0212" stop-opacity="0"/></linearGradient>
<linearGradient id="low" x2="0" y1="1" y2="0"><stop stop-color="#0b0212" stop-opacity=".8"/><stop offset=".22" stop-color="#0b0212" stop-opacity="0"/></linearGradient></defs>
<rect width="984" height="560" fill="url(#side)"/><rect width="984" height="560" fill="url(#low)"/>'''


def main():
    if len(sys.argv) not in (2, 3): sys.exit(__doc__)
    out = os.path.abspath(sys.argv[1]); os.makedirs(out, exist_ok=True)
    if len(sys.argv) == 3:
        src = pathlib.Path(sys.argv[2]).resolve()
        back = f'<image href="{(src / "library_hero.jpg").as_uri()}" x="-376" width="{1920 * 560 / 620:.1f}" height="560"/>'
        head = title(src / 'logo.png').replace('<svg ', '<svg width="437" height="207" style="display:block" ', 1)
    else:
        back = ('<rect width="984" height="560" fill="url(#night)"/>' + art.rays(690, 250, 0, 900, 28, .07) + art.laurel(690, 250, 170, 40, 9)
                + art.glass(686, 262, 3) + art.liquid(984, 560, 470, 4))
        font = 'font-family="Didot, Bodoni 72, Georgia, serif"'
        head = picture(500, 220, f'<text x="26" y="112" {font} font-size="52" fill="url(#gold)">Drunken Goddess</text>'
                                 f'<text x="28" y="160" {font} font-size="28" letter-spacing="13" fill="#ff9db3">REFLUX VITA</text>')
    with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as tmp:
        shot(os.path.join(out, 'bg.png'), 984, 560, picture(984, 560, back + SHADE), tmp)
        shot(os.path.join(out, 'title.png'), 500, 220, head, tmp)
    print('written to', out)


if __name__ == '__main__':
    main()
