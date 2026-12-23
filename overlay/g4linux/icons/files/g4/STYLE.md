# G4 Linux icons: the style

22 December 2026. Drawn as SVG by `draw.py` (base, dock, apps, things and tint.py); `install.py` makes the PNGs and
the icon themes as the icons package is built.

## The idea
**One real, familiar object per icon, recognised at once, on a strong colour.** Music's record is the benchmark.
If an icon needs an effect to be interesting, it has the wrong object.

## Grid
- 64 units square. The tile is 56 by 56, from 4 to 60.
- The object sits in the middle 40 units (12 to 52). Wide things are about 40 by 27 to 33; round things about 39.
- At most four parts to an object. Gaps and lines are at least 2 units, main strokes 2.8 to 3.8.
- Outer corners of objects are 4 to 6 units, small parts 1.5 to 2.

## Tile
- 56 units, with smooth corners that take up 17.5 units of each side and run into the edge without a visible join.
- A gentle two-tone gradient, straight down, of one hue. No outline on coloured tiles.
- App tiles are the same in Light and Dark. A white tile is for nothing but tinted Mail.

## Colours: one per app
| Icon | Tile, top | Tile, bottom |
|---|---|---|
| activity | #35705f | #1c4238 |
| archives | #c48a55 | #8f5b2c |
| backups | #4a93e6 | #1f5cb4 |
| benchmark | #a8447e | #6a1d4b |
| books | #b24a58 | #7a2734 |
| browser | #4a6cf0 | #2f45cc |
| calculator | #ff9a4a | #e0601a |
| calendar | #ee5177 | #c92a55 |
| camera | #6a78dc | #37429c |
| clock | #ff7a52 | #d8421f |
| console | #8a9a4a | #5d6b28 |
| contacts | #ff9478 | #dc5540 |
| dictionary | #3f6fd8 | #223f9c |
| diskutil | #6f9cc0 | #3c6489 |
| editor | #62a4f5 | #2b68cf |
| files | #2f93ff | #0a5cd6 |
| fontbook | #8c5aa6 | #583070 |
| guide | #9c4d1f | #5a2407 |
| help | #4fa3e8 | #2467b4 |
| install | #3fbf86 | #1b8558 |
| lathe | #2f62cc | #17337f |
| launchpad | #39405e | #1f2338 |
| mail | #45b864 | #208a49 |
| maps | #6fb84a | #377a24 |
| mixer | #ef5a5f | #b1262f |
| msx-games | #e8604f | #a82f2b |
| msx-ianna | #7d8f45 | #465321 |
| msx-mutants | #1c86a8 | #0a3f5e |
| msx-triton | #3a3f86 | #181b45 |
| music | #ffbf3d | #f59412 |
| notes | #f0935a | #c65c20 |
| passwords | #d9b23a | #997210 |
| photos | #b4d642 | #7fae1e |
| pictures | #cf86a6 | #93496b |
| podcasts | #22bfae | #0b8a8d |
| program | #a3adbb | #6d7787 |
| radio | #c96a4a | #8a3a22 |
| reminders | #ffd447 | #e3a008 |
| scan | #a8937c | #6b5844 |
| settings | #9a72ea | #6d45c4 |
| stickies | #8ea4bc | #5b708a |
| store | #45b4f5 | #1a7fd6 |
| terminal | #61748f | #3f4e66 |
| torrents | #4468b8 | #22386f |
| update | #38bdd8 | #127f9f |
| videos | #cf4fc4 | #93268f |
| voicememos | #25bfcb | #0b7c8e |
| wifi | #5b8def | #3155c4 |
| genre-adventure | #c98a4c | #86501e |
| genre-arcade | #f0568f | #b3215c |
| genre-board | #a9774a | #6f4420 |
| genre-cards | #3f9d5a | #1d6235 |
| genre-emulator | #5f7fa8 | #334f73 |
| genre-platform | #4cb8ee | #1c78bd |
| genre-puzzle | #38b48e | #157056 |
| genre-racing | #f0a02e | #c4660c |
| genre-shooter | #3d4a86 | #1c2450 |
| genre-strategy | #8a6fb8 | #523a80 |
| genre-tool | #7d8a99 | #495563 |

- An object has its main colour, one deeper or paler tone of the same hue, and at most one accent: the record's
  label, the cursor, today's square, the sun.
- Icons side by side in the Dock have clearly different hues.
- Paua (#19b394, #1583d8, #6a4fd6) appears only in the G4 mark and across Launchpad's nine squares.

## The accent
- Files, the folders and the Trash follow Settings' accent; blue is the default. Each accent has seven named colours in
  `dock.py` (ACCENTS): tile0, tile1, pale, back, front0, front1, glyph. Change them there and nowhere else.
- Folders and the Trash are objects without a tile. A kind of folder has one flat glyph on its front.
- "Tint app icons" (off by default) redraws our apps in four steps of the accent (`tint.py`), so neighbours still differ.
- Claude and other people's programs are never tinted, and never redrawn: they show their own project's icon.

## File types, devices and alerts
- File types: one white page with a folded corner and one coloured mark. Devices: grey and blue objects without a tile.
- Alerts: round for information and questions, a triangle for a warning, a square for an error, each with its own mark, so they don't rely on colour.

## The App Store's kinds
- `genre-*`: for a program whose own icon isn't on the Mac yet, or that has none.

## Depth
- One soft shadow, under the tile: 1.2 units down, blurred 1.3, 20% dark. From 48 pixels up only.
- Objects are flat. Depth comes from one overlapping layer (the folder's back, the second photograph).
- No bevels, reflections, textures, noise or painted gloss.

## Sizes
- **512 to 48:** the large drawing.
- **32, 24, 16:** each its own drawing, with rectangles on whole pixels and a 1-pixel margin round the tile.
- 32 keeps the object and one accent. 24 drops the globe's land. 16 also drops the second photograph and the record's rings.

## Originality
- Not allowed: a compass, petals, a smiling face, a white envelope on blue, a music note on red, white or pink,
  a plain grey gear, a black tile with ">_", or another program's logo.
- Also avoided: a white globe with a ring round it on blue or violet (a well-known phone browser's).
- Ours: the folder's tab is on the right; the browser is a desk globe on its stand; the prompt has a block cursor.
- Check each new icon beside the other big sets' icon for the same job, at 32 pixels, without labels.
- No four squares two by two, in any colours, and never green, yellow, red and blue together. Applications is nine small
  squares, as Launchpad is. No play button in a box (Videos' folder and film files are a strip of film), and a gamepad's
  buttons are all one colour.
- Also: no pin on a folded map (Maps), no rings on purple (Podcasts), no plain black dial (Clock).
- Claude's icon is left as it is.
