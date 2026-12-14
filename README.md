<div align="center">

# PIXSHOT

**Screenshots, markup and GIF recording in one tiny pixel-art tool.**

One `PixShot.exe`, **~160 KB**: no installer, no runtime, lives in the tray.

[Русский](README.ru.md) · English

<img src="docs/demo.gif" alt="PixShot demo" width="860">

</div>

## How it works

Press **PrtScn** (or click the tray icon). The screen freezes:

- **Drag** to select a region, or **click** a window to take exactly that window.
- Mark it up: arrow, box, oval, line, pen, marker, pixelate, text and numbered steps, in 6 colors and 3 sizes.
- **Enter** copies it to the clipboard and saves a PNG to `Pictures\PixShot`; both can be switched in Settings. **Ctrl+C** only copies, **Ctrl+S** only saves, **Ctrl+Shift+S** asks where to save.
- **Pin** keeps the shot on top of other windows: drag it, scroll to zoom, double-click to close.

**Shift+PrtScn** takes the whole monitor under the mouse cursor. **Ctrl+PrtScn** records a GIF: select an area, press **RECORD**, then press **STOP** or the same keys again.

## Features

- **Window snapping**: windows under the cursor are highlighted while you select. A magnifier shows exact pixels, the cursor position and the color (**C** copies `#RRGGBB`).
- **Precise selection**: 8 handles, arrow keys move it by 1 px, Shift+arrows resize, Ctrl+A selects the monitor.
- **Clean markup**: anti-aliased shapes with a soft shadow, marker highlighting and pixelation for hiding private data. Undo and redo for all of it.
- **GIF recorder**: 15 fps with the mouse cursor, an adaptive palette for every frame, and only the changed area stored. The red frame and control strip are not recorded. Recording stops by itself after 2 minutes. The finished GIF is copied as a file, ready to paste into a chat.
- **History** with thumbnails of everything in the PixShot folder: open, copy again or show in Explorer.
- **Delay timer** of 3, 5 or 10 seconds, with a countdown on the LCD.
- **Tray app**: the close button keeps it running (optional), single instance, optional start with Windows.
- The same retro style as [Pixflash](https://github.com/dr4y17/pixflasher) and [PixSend](https://github.com/dr4y17/pixsend): LCD with the camera mascot, chiptune shutter, RU/EN/中文.

## Keys

In the main window: `Enter` takes a shot, `Tab` switches tabs, `L` toggles the log.

While selecting:

| Key | Action |
|---|---|
| `Enter` / double-click | Done: copy and/or save (see Settings) |
| `Esc` / right-click | Cancel |
| `Ctrl+C` / `Ctrl+S` / `Ctrl+Shift+S` | Copy / save / save as |
| `A` `R` `O` `L` `P` `M` `B` `T` `N` | Arrow, box, oval, line, pen, marker, pixelate, text, step |
| `V` or `Space` | Back to moving the selection |
| `1`…`6`, `[` `]`, mouse wheel | Color, size |
| `Ctrl+Z` / `Ctrl+Y` | Undo / redo |
| `C` | Copy the color under the cursor |
| Arrows, `Shift`+arrows, `Ctrl+A` | Move, resize, whole monitor |

### Hotkeys

| Preset | Region | Full screen | GIF |
|---|---|---|---|
| 1 | `PrtScn` | `Shift+PrtScn` | `Ctrl+PrtScn` |
| 2 | `Alt+Shift+S` | `Alt+Shift+F` | `Alt+Shift+G` |
| 3 | `Ctrl+Alt+S` | `Ctrl+Alt+F` | `Ctrl+Alt+G` |

To set your own, open the settings tab and press **+** next to the hotkey, then press the combination (Esc cancels). Any key works, alone or with Ctrl / Alt / Shift / Win (e.g. just `End`). A single key is taken over system-wide, so it no longer types in other programs. Full screen and GIF get the same key with Shift and then Ctrl or Alt added, e.g. `End` → `Shift+End` / `Ctrl+End`, `Ctrl+Q` → `Ctrl+Shift+Q` / `Ctrl+Alt+Q`. The **>** button cycles through the presets and your own combination.

If another program already uses the keys, PixShot picks the next free preset and shows it. On Windows 11, `PrtScn` opens the Snipping Tool by default; to give it to PixShot, turn off *Settings → Accessibility → Keyboard → Use the Print screen key to open screen capture*.

## Files

Shots are saved as `PixShot_YYYY-MM-DD_HH-MM-SS.png` (or `.gif`). Settings live in `PixShot.ini` next to the exe.

Typed text uses the built-in pixel font: Latin and Cyrillic letters (shown as capitals), digits and punctuation.

## Building

```sh
./build.sh          # needs mingw-w64 → out/PixShot.exe
```

## Tests

| | |
|---|---|
| `tests/check_img.py` | Builds the PNG/GIF encoders and markup renderer natively; checks that the PNG decodes byte-exact and that GIF frames match. |
| `tests/gifbench.c` | Encoder speed: a full-screen 1080p GIF frame ~45 ms, a 4K PNG ~0.45 s. |
| `tests/preview.c` | Renders every screen and the selection editor on a mock desktop; `tests/render_docs.py` builds `docs/demo.gif`. |
| `tests/windows/ps_test.ps1` | On Windows: `--selftest` encodes with the real exe and writes the PNG next to its raw pixels for a byte-exact check; starts the GUI and checks single instance. |

## License

GPL-3.0-or-later. CJK glyphs: [Fusion Pixel Font](https://github.com/TakWolf/fusion-pixel-font) (SIL OFL 1.1).
