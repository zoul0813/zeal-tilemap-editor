# zeal-tilemap-editor

A native ZealOS tilemap editor that complements
[`zoul0813/zeal-sprite-editor`](http://tmaster.local:3000/zoul0813/zeal-sprite-editor/src/commit/a4e0008f5305c0b75b4d9faf1f4bdec25a7b7eab).
It edits two layers on maps up to 80×40 tiles, links existing `.zts` and `.ztp`
art without modifying those files, and supports row-major `.ztm` interchange
with one file per layer. [TF setup, controls and save recovery](docs/QUICKSTART.txt)
· [Native format and file compatibility](docs/FORMAT.md).

## Workflow

Start with the included `demo.ztme`, or press **N** and pick a raw tileset to
create a map. Edit with arrows, Space and Backspace; **Tab** switches layers,
**I** samples a tile, and **F3** opens the paged picker. **F2** saves both
layers as one map. **A** saves to another path. Use the **F10** map menu for
raw import/export, relinking, background fill, grid and active-layer view.
**F5** presents the exact palette; normal editing reserves six on-screen UI
colors and maps conflicting *display* colors to nearby palette entries.

Additions to a tileset preserve existing map IDs only when appended. Inserting
or reordering patterns in the sprite editor changes what old indices mean.
If a native map's art is missing or changed, **O** can retry with explicit
relink paths. Relinking checks ID coverage but does not remap anything. Moving
art and a saved map together preserves relative references. Native saves are
staged and backed up, not atomic. See the recovery instructions before moving
or deleting `.ztb` or `.ztt` files. Raw export requires new output filenames.

## Reproduce

From a clean checkout, use the stock Zeal development environment:

```sh
zde --no-tty cmake
zde --no-tty exec sh -ec 'cc -std=c99 -Wall -Wextra -Werror -Isrc src/map.c src/paths.c tests/mapcheck.c -o /tmp/mapcheck && /tmp/mapcheck'
python3 tests/editor.py --rocket /path/to/pinned/zeal-sprite-editor/examples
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
