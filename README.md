# zeal-tilemap-editor

A general-purpose ZealOS companion to `zoul0813/zeal-sprite-editor` at
`a4e0008f5305c0b75b4d9faf1f4bdec25a7b7eab`. This revision is a **native
preview**, not the working file editor. It generates synthetic art, and the
path dialog is a cancel/return stub. It cannot open, save or export a map.

## Try the preview

From the project root run `zde --no-tty cmake`. It builds `bin/ztme.bin` and
`bin/ztme.map`. Launch `ztme` from ZShell for 8bpp or `ztme 4` for 4bpp. Use
arrows, Space, Backspace, Tab, V (active layer only), F3 (picker), F5 (exact
artwork), O (stub dialog) and Q (return to ZShell). The preview does not modify
assets or any user files. It starts with an 80×40 synthetic two-layer map.

Run `python3 tests/preview.py` in the worker shell. It stages the binary on a
copy of the supplied ROM, uses a private copy of `$ZEAL_TF_BASE`, enters the
application from ZShell and writes native frames, command scripts and JSONL
under `tests/out/`. Do not use a physical card for these tests. The pinned
ZealOS build dependency is `df2a2759cc7dc6c6debe999a23281cd1656bdf0e`, the
VideoBoard SDK is `4583a669ac24d50c27762debad36dfaf1f097bf5`, and the tested
emulator is zeal-headless 2.0.0-rc2. No non-stock toolchain dependencies.

## Product decisions (LAB-77, plan revision 4)

The editor will keep both layers in a compact `.ztme` file for maps up to
80×40. The chosen width and height determine how many cells are stored. Empty
foreground is separate from all tile IDs; background erase paints a configurable
visible fill tile (initially tile 0). The map links `.zts` and optional `.ztp`
by paths relative to the map, never writing the asset files. Raw `.ztm` is one
row-major byte per cell and one file per layer. Foreground export substitutes
255 by default for empties; literal tile 255 remains distinct only in the
native format. Native 4bpp supports up to 512 tiles; raw export rejects IDs
above 255 rather than truncating them. These decisions apply to this product,
not all Zeal software.
