# Zeal Tilemap Editor

Build two-layer tile maps for the Zeal 8-bit Computer. Maps link to a `.zts` tileset from [Sprite Editor](https://github.com/zoul0813/zeal-sprite-editor) and an optional `.ztp` palette. Save editable maps as `.ztme`.

![The included two-layer demo map in Zeal Tilemap Editor on the native emulator](examples/editor.png)

## Install and build

With [Zeal Development Environment (ZDE)](https://github.com/zoul0813/zeal-dev-environment) installed, run these commands from the editor checkout:

```sh
zde deps install zos zvb coreutils zgdk zui
zde cmake
```

## Update

From the editor checkout, pull the latest source, sync the dependencies, and rebuild:

```sh
git pull --ff-only
zde deps install zos zvb coreutils zgdk zui
zde cmake
```

Replace the executable on your TF card with the newly built copy from `bin/`.

## Run

Copy `bin/ztme.bin` and the [demo files](examples/) (`demo.ztme`, `demo.zts`, and `demo.ztp`) to the same directory on a writable TF card. In ZShell, change to that directory and run:

```sh
./ztme.bin demo.ztme
```

On a FAT16 drive limited to 8.3 filenames, use `DEMO.ZTM` for `demo.ztme` and run `./ztme.bin DEMO.ZTM`. The tileset and palette already fit the 8.3 limit.

Press **F3** to choose a brush, then **Space** to place it. Press **Tab** to switch between the background (BG) and foreground (FG) layers. Press **A** to save a copy of the demo. Launch without an argument to choose **New** or **Open**.

## Controls

Press **F10** to open the menus and **F1** for help. Use the arrow keys and Enter to choose a command, or click with a ZealOS `#MOUS` mouse. Use **F2** to save, **A** to save a copy, and **Q** to quit.

| Keys | Action |
|---|---|
| Arrows | Move cursor; scroll at map edges |
| P / E | Pencil / Eraser |
| Space / hold Space | Apply tool / paint a moving stroke |
| Backspace | Erase one cell |
| I | Pick tile from active visible layer |
| Tab | Select the other active layer |
| 1 / 2 | Toggle BG / FG visibility independently |
| Page Up / Page Down | Previous / next brush tile on the canvas; previous / next browser page |
| Home / End | First / last brush ID |
| F3 | Browse tiles: arrows, Page Up/Down, Enter, Esc |
| G / F5 | Toggle grid / exact palette view |
| N / O | New / Open map |
| Esc | Cancel the current dialog or stroke |

## Make a map

Choose **New** from the launcher. Enter the tileset path, optional palette,
map dimensions, depth, and 4bpp palette bank. Leave the palette path blank
to look beside the tileset, or enter `-` to use the built-in palette. Use
Tab to move between fields and Ctrl+U to clear a field.

Choose a brush and paint on the active layer. The side panel shows the brush,
active layer, and visibility. A hidden active layer stays unchanged.
An opaque FG tile can cover a BG edit. If you see **BG UNDER FG**, hide the
foreground to inspect the background. **NO CHANGE** means the tile is already
in the requested state.

Erasing BG assigns a fill tile (initially tile 0). Set the fill for future
erases under **Edit → Background Fill**. Erasing FG removes occupancy, so
any tile ID, including 0 and 255, can be painted on the foreground.

The editing view reserves six display colors for the UI. Use **F5** to
inspect the original palette colors with the current layer visibility.

## Open maps and linked art

Use **O** to open an editable map. The editor validates the native `ZTME` header and map data regardless of the filename extension. Maps refer to tileset and palette paths relative to the map file. Keep the map and its linked art on the same drive. Preserve the relative paths; moving the map and its asset tree together preserves references. **A** (Save As) recalculates relative references for the new map location but does not copy assets.

If art is missing or changed, use **F10 → Tiles → Relink Art** to provide replacement paths. Relinking checks that the tileset covers IDs used by the map; it does not remap IDs. To preserve how existing maps look, append tiles to a tileset. Inserting or reordering tiles changes the meaning of existing IDs. A 4bpp map uses one palette bank for both layers; the linked `.ztp` contains RGB565 colors.

## Raw `.ztm` interchange

Raw `.ztm` stores exactly one byte per cell in row-major order (top-left first). It has no header, layer-occupancy bits or 4bpp palette-bank information. Use **Import Raw Layer** for these files. **Open** requires the native `ZTME` header, even when the filename ends in `.ztm`.

- Import with **F10 → Edit → Import Raw Layer**. It replaces the selected layer and expects exactly width × height bytes. FG bytes are literal IDs by default; if the source uses an empty marker, set it explicitly in the form. BG import has no empty-marker semantics.
- Export with **F10 → Edit → Export Raw Pair** and choose new filenames for the BG and FG outputs. Empty FG cells use marker **255** by default. Export does not change the native map or its dirty state.
- **Marker collision:** raw output cannot distinguish empty FG exported as 255 from an occupied tile whose ID is 255. Export warns about a collision. Choose another marker if the receiving tool supports one, or keep `.ztme` as the lossless editable original. On import, interpret 255 (or another byte) as empty only if the source actually uses it as a marker.
- **ID limits:** raw bytes represent IDs 0–255; export refuses maps containing higher IDs. Native 4bpp maps can retain IDs through 511 (tileset capacity 512); 8bpp capacity is 256. Raw export also omits the selected 4bpp bank. Keep `.ztme` and linked art to preserve these distinctions.

## Save and recovery

Native saving stages a new map and creates a backup before replacement; paired file operations are not atomic. Leave free space for temporary files. After an interrupted write, do not retry over the damaged file or delete recovery companions. In the same folder, `.ztb` contains the previous map and `.ztt` the staged new map. Saving directly to either recovery filename uses `.zsb` for the backup and `.zst` for the staged map. Copy the complete candidate you want to a **new native map filename in that folder**, open it, and verify dimensions, layers and links. Keep both companions until the recovered copy is confirmed. If one raw-export file reports a write failure, the other layer may already have been written: inspect outputs and use new filenames for another attempt.

## Test

See the [test guide](tests/README.md#run-the-editor-tests) for the file format, emulator, and package checks.

## License

[Apache License 2.0](LICENSE).
