# The game's web icon

A brass open book on the house's dark, with an oxblood ribbon and a brass rim. `icon_16.svg` is the book alone, bold,
for 16 px. The web build's page icon (`project/export/icon.svg`) is a copy of `icon.svg`.

Made by `art/tools/icon_assets.py` (headless Edge draws each SVG at its size):

| File | Use |
|---|---|
| `icon.svg`, `icon_16.svg` | The sources |
| `icon_16.png` … `icon_512.png` | The icon at 16, 32, 48, 64, 128, 180 (Apple touch), 192 and 512 px (web manifest) |
| `favicon.ico` | 16, 32, 48 and 256 px in one file |
