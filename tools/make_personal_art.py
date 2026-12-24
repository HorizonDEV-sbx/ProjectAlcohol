#!/usr/bin/env python3
"""Vita bubble art from the game's own pictures, for the user's personal build only.
make_personal_art.py <folder with library_hero.jpg and logo.png> <output folder>
Both come from Steam's library cache (appcache/librarycache/<app id>). Keep the output out of the repository."""
import os, pathlib, sys, tempfile
from make_livearea import save, save_button

src, out = map(os.path.abspath, sys.argv[1:3])
HERO, LOGO = (pathlib.Path(src, n).as_uri() for n in ('library_hero.jpg', 'logo.png'))
SHADE = ('<linearGradient id="low" x1="0" y1="0" x2="0" y2="1"><stop offset=".45" stop-color="#0b0212" stop-opacity="0"/>'
         '<stop offset="1" stop-color="#0b0212" stop-opacity=".85"/></linearGradient>')
# Darkens the edges of the blurred bar behind the start image.
DARK = ('<radialGradient id="dark" r=".75"><stop offset=".2" stop-color="#0b0212" stop-opacity=".25"/>'
        '<stop offset="1" stop-color="#0b0212" stop-opacity=".92"/></radialGradient><rect width="840" height="500" fill="url(#dark)"/>')
BLUR = '<filter id="blur"><feGaussianBlur stdDeviation="3"/></filter>'
# Style a1 has frame2 on the right of the start image, 260 x 260: the quick start button of vita/src/quick.c.
# It puts the start image in the middle: x 280-560, y 139-297 of the background.
TEMPLATE = '''<?xml version="1.0" encoding="utf-8"?>
<livearea style="a1" format-ver="01.00" content-rev="1">
  <livearea-background>
    <image>bg.png</image>
  </livearea-background>
  <gate>
    <startup-image>startup.png</startup-image>
  </gate>
  <frame id="frame2">
    <liveitem>
      <image>quick.png</image>
      <target>psla:-play</target>
    </liveitem>
  </frame>
</livearea>
'''


def hero(w, h, x, y, height):
    """The part of the hero picture from (x, y), `height` pixels tall, over the whole w x h image."""
    k = h / height
    return f'<image href="{HERO}" x="{-x * k:.1f}" y="{-y * k:.1f}" width="{1920 * k:.1f}" height="{620 * k:.1f}"/>'


def logo(x, y, w):
    return f'<image href="{LOGO}" x="{x}" y="{y}" width="{w}" height="{w * 360 / 640:.0f}"/>'


def shade(w, h):
    return f'{SHADE}<rect width="{w}" height="{h}" fill="url(#low)"/>'


ART = {
    'icon0': (128, 128, hero(128, 128, 1050, 0, 470)),
    'pic0': (960, 544, hero(960, 544, 826, 0, 620) + shade(960, 544) + logo(530, 292, 420)),
    'livearea/contents/bg': (840, 500, f'{BLUR}<g filter="url(#blur)">{hero(840, 500, 385, 20, 230)}</g>' + DARK + logo(235, 292, 370)),
    'livearea/contents/startup': (280, 158, hero(280, 158, 1010, 60, 330)
                                  + '<rect x="2" y="2" width="276" height="154" fill="none" stroke="#ff5c93" stroke-width="3"/>'),
}
with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as tmp:
    for name, drawing in ART.items():
        save(os.path.join(out, name + '.png'), drawing, tmp)
pathlib.Path(out, 'livearea/contents/template.xml').write_text(TEMPLATE)
save_button(os.path.join(out, 'livearea/contents/quick.png'))
print('written to', out)
