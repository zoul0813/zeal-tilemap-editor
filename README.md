# zeal-tilemap-editor

Companion to [Zeal Sprite Editor](http://tmaster.local:3000/zoul0813/zeal-sprite-editor/src/commit/a4e0008f5305c0b75b4d9faf1f4bdec25a7b7eab). See the [native format and file compatibility](docs/FORMAT.md).

![The included two-layer demo map in Zeal Tilemap Editor on Zeal Native Emulator](examples/editor.png)

## User guide

The Zeal Tilemap Editor is a native ZealOS application for building two-layer tile maps. It links `.zts` tile art and an optional `.ztp` palette, and saves editable maps as `.ztme`. A map stores tile IDs and foreground occupancy; it does not edit the linked artwork or palette.

## Try it

Copy the packaged `ztme` directory to the root of a writable TF card, preserving existing files. In ZShell, change to that directory (for example, `cd T:/ztme`; use the drive letter shown on your system) and run:

```sh
./ztme.bin demo.ztme
```

The demo opens a two-layer sample map. The repository copies are in
[`examples/`](examples/): keep `demo.ztme`, `demo.zts`, and `demo.ztp` together.
The suite ZIP uses the same map bytes under `suite.ztme`. To start without a map argument, run `./ztme.bin` and choose **New** or **Open**. `ztme.bin` is a ZealOS executable, not a bootable ROM. This guide describes documented behavior; it does not claim physical-device testing.

## Controls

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
| F1 / F10 | Help / menus |
| N / O | New / Open map |
| F2 / A | Save / Save As |
| Q / Esc | Quit / cancel; confirm unsaved changes |


## Make a map

From the launcher, choose **New** (N). Enter a `.zts` tileset path, an optional `.ztp` palette path, map dimensions, depth and (for 4bpp) palette bank. Tab moves between fields; Ctrl+U clears the current field. Leave the palette path empty to search beside the tileset, or enter `-` to use the built-in palette. New maps link these assets; they do not modify them.

On the canvas, move with the arrows. Choose a brush with **F3** to browse tile thumbnails: arrows move, Page Up/Page Down change pages, Enter selects and Esc cancels. On the canvas, **Page Up** selects the previous brush tile and **Page Down** selects the next. They stop at the first/last ID without changing the map or cursor. The brush panel shows `PGUP PREV` and `PGDN NEXT`; **F10 → Tiles** also offers **Previous Tile** and **Next Tile**.

Press **P** for Pencil and **E** for Eraser. Space applies the selected tool at the current cell; hold Space while moving to paint a stroke. Backspace erases one cell. Press **I** to sample the tile under the cursor from the active visible layer; on FG, the cell must be occupied.

Press **Tab** to switch the active layer. **1** toggles BG visibility and **2** toggles FG visibility. Selection determines where edits happen; visibility is an independent display choice. A hidden active layer is not silently edited. Visibility changes do not alter or dirty the map.

Save with **F2**, or use **A** for Save As. Use `.ztme` for the editable map. Reopen with **O** or pass the map path when launching.

## Workspace and tiles

The canvas shows the composition of visible BG and FG. An opaque foreground tile can cover a background edit; hide FG with **2** to inspect BG beneath it. Partially transparent foreground pixels may leave BG visible. The side panel identifies the active layer, brush and visibility.

BG cells always have a tile ID. Erasing BG assigns the configured fill tile (initially tile 0); use **F10 → Edit → Background Fill** to choose the fill for later erases. Changing the setting does not repaint existing cells. FG cells have separate occupancy, so no tile ID—including 0 or 255—means empty in `.ztme`. **NO CHANGE** indicates an operation would leave the cell unchanged; **BG UNDER FG** may indicate a BG edit obscured by opaque FG.

**F3** opens the paged brush browser and returns to the same canvas position. **Home/End** select the first/last tile ID. **G** toggles the grid; **F5** shows exact palette colors while respecting layer visibility. Normal editing reserves six display colors for the UI and may approximate conflicting artwork colors onscreen; this display approximation does not change stored IDs or palette data. **F10** opens menus: left/right switches menus, up/down selects commands, arrows stop at the ends, Enter activates and Esc closes. **F1** opens help.

## Open maps and linked art

Use **O** to open `.ztme`. Maps refer to tileset and palette paths relative to the map file. Keep linked art at those paths; moving the map and its asset tree together preserves references. **A** (Save As) recalculates relative references for the new map location but does not copy assets.

If art is missing or changed, use **F10 → Tiles → Relink Art** to provide replacement paths. Relinking checks that the tileset covers IDs used by the map; it does not remap IDs. To preserve how existing maps look, append tiles to a tileset. Inserting or reordering tiles changes the meaning of existing IDs. A 4bpp map uses one palette bank for both layers; the linked `.ztp` contains RGB565 colors.

## Raw `.ztm` interchange

Raw `.ztm` stores exactly one byte per cell in row-major order (top-left first). It has no header, layer-occupancy bits or 4bpp palette-bank information. Treat it as an interchange format, not a replacement for editable `.ztme`.

- Import with **F10 → Edit → Import Raw Layer**. It replaces the selected layer and expects exactly width × height bytes. FG bytes are literal IDs by default; if the source uses an empty marker, set it explicitly in the form. BG import has no empty-marker semantics.
- Export with **F10 → Edit → Export Raw Pair** and choose new filenames for the BG and FG outputs. Empty FG cells use marker **255** by default. Export does not change the native map or its dirty state.
- **Marker collision:** raw output cannot distinguish empty FG exported as 255 from an occupied tile whose ID is 255. Export warns about a collision. Choose another marker if the receiving tool supports one, or keep `.ztme` as the lossless editable original. On import, interpret 255 (or another byte) as empty only if the source actually uses it as a marker.
- **ID limits:** raw bytes represent IDs 0–255; export refuses maps containing higher IDs. Native 4bpp maps can retain IDs through 511 (tileset capacity 512); 8bpp capacity is 256. Raw export also omits the selected 4bpp bank. Keep `.ztme` and linked art to preserve these distinctions.

## Save and recovery

Native saving stages a new map and creates a backup before replacement; paired file operations are not atomic. Leave free space for temporary files. After an interrupted write, do not retry over the damaged file or delete recovery companions. In the same folder, `.ztb` contains the previous map and `.ztt` the staged new map. Copy the complete candidate you want to a **new `.ztme` filename in that folder**, open it, and verify dimensions, layers and links. Keep both companions until the recovered copy is confirmed; a partially written `.ztme` may not open. If one raw-export file reports a write failure, the other layer may already have been written: inspect outputs and use new filenames for another attempt.

## Reproduce

From a clean checkout, use the stock Zeal development environment:

```sh
zde --no-tty cmake
zde --no-tty exec sh -ec 'cc -std=c99 -Wall -Wextra -Werror -Isrc src/map.c src/paths.c tests/mapcheck.c -o /tmp/mapcheck && /tmp/mapcheck'
python3 tests/editor.py --rocket /path/to/pinned/zeal-sprite-editor/examples
python3 tests/suite.py
python3 tests/space.py
python3 tools/package.py zeal-tilemap-editor-tf.zip
python3 tests/packagecheck.py zeal-tilemap-editor-tf.zip
```

`bin/ztme.bin` is the ZealOS executable, **not** a ROM. `bin/ztme.map` is its
linker map. Run the Python emulator tests from the worker shell with
`zeal-stage`, `zeal-headless`, `$ZEAL_OS_ROM` and `$ZEAL_TF_BASE` available.
Tests write only isolated copies under `tests/out/`. The pinned ZealOS SDK is
`df2a2759cc7dc6c6debe999a23281cd1656bdf0e`, the VideoBoard SDK is
`4583a669ac24d50c27762debad36dfaf1f097bf5`, and the tested emulator is
zeal-headless 2.0.0-rc2.

## Product decisions (LAB-77, approved plan revision 4)

Editable maps store the chosen dimensions and both layers. The background erase
operation paints a configurable visible fill tile; foreground erase removes
occupancy without reserving tile 0 or 255. Raw export defaults to marker 255
for absent foreground cells, regardless of tileset size, and warns when a
painted tile matches it. Import defaults to literal IDs. Raw output rejects
IDs above 255; native 4bpp preserves all 512. Paths are map-relative on the
asset drive. The product is not tied to a specific game or level format.

## Suite UI decision (LAB-78, approved plan revision 1)

David asked for the sprite editor’s top-menu placement and keyboard idioms,
accessible brush selection and independent layer visibility. The tilemap
editor shares its dark/mint/gold palette, top tabs, F10 menu navigation and
F3 16×8 paged thumbnail browser. The side panel replaces sprite ink swatches
with a brush and explicit active/visible layer indicators. The browser uses
raw zero-based tile IDs instead of sprite ordinals; Tab changes layer instead
of swatch focus. View replaces Palette because the tilemap editor does not
edit palette data. There is no mouse or pixel-tool parity requirement.

The composite starts with both layers visible on each successful load.
Visibility does not alter map bytes or dirty state. Paint, erase and pick
are blocked on a hidden active layer. A changed BG tile fully covered by
visible FG gets `BG UNDER FG`; partially transparent foreground still lets
BG pixels show through. An identical stamp is `NO CHANGE`, not a mutation.
The browser and canceled forms preserve cursor, scroll and layer state.

### Shared Zeal UI build (LAB-84)

In ZDE with the Zeal OS and VideoBoard SDKs installed, install ZUI through
the Software Collection and build from this editor's root:

```sh
zde --no-tty deps install zui
zde --no-tty cmake
```

`UI-PIN` names the exact SDK source revision used for this review. Use a
catalog with that pin; for the unpublished LAN entry see the
[review catalog setup](https://tmaster.local:13443/retro-lab/zeal-ui-lib/src/branch/feature/LAB-84-shared-editor-ui/docs/suite-build.md#software-collection-setup).
ZDE sets `ZUI_PATH`; no manual path configuration is needed.

The editor discovers `ZUI::Core` and `ZUI::SuiteTheme` through CMake.
There is no source copy and no build-time dependency fetch. UI palette indices and
bitmap display are separate from the serialized document and its palette.
