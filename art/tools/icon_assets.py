"""The game's web icon (the lead, 2026-11-28; the web build's project/export/icon.svg): the app and page icon at every
size and a favicon.ico, from art/ui/icon/icon.svg and icon_16.svg (the book alone, bold, for 16 px), drawn by headless
Edge. Writes into art/ui/icon/.

    python art/tools/icon_assets.py
"""
import os
import subprocess

from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
ART = os.path.dirname(HERE)
D = os.path.join(ART, 'ui', 'icon')
EDGE = os.environ.get('BLISS_CHROMIUM') or r'C:\Program Files (x86)\Microsoft\Edge\Application\msedge.exe'


def edge_png(svg, size, out):
    """Headless Edge draws the SVG at `size` px (the browser's own renderer, as the page will)."""
    url = 'file:///' + os.path.join(D, svg).replace('\\', '/')
    html = os.path.join(os.environ.get('TEMP', D), 'mm_icon.html')
    with open(html, 'w', encoding='utf-8') as f:
        f.write(f'<html><body style="margin:0;background:transparent"><img src="{url}" width="{size}" height="{size}"></body></html>')
    subprocess.run([EDGE, '--headless=new', '--disable-gpu', '--hide-scrollbars', f'--window-size={size},{size}',
                    '--default-background-color=00000000', f'--screenshot={out}', 'file:///' + html.replace('\\', '/')],
                   check=True, capture_output=True, timeout=60)


def icons():
    for s in (32, 48, 64, 128, 180, 192, 256, 512):
        edge_png('icon.svg', s, os.path.join(D, f'icon_{s}.png'))
    edge_png('icon_16.svg', 16, os.path.join(D, 'icon_16.png'))
    ims = {s: Image.open(os.path.join(D, f'icon_{s}.png')).convert('RGBA') for s in (16, 32, 48, 256)}
    ims[256].save(os.path.join(D, 'favicon.ico'), sizes=[(16, 16), (32, 32), (48, 48), (256, 256)],
                  append_images=[ims[16], ims[32], ims[48]])


def main():
    os.makedirs(D, exist_ok=True)
    icons()
    print('ok')


if __name__ == '__main__':
    main()
