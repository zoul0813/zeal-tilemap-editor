# Native `ZTME` version 1

All multibyte integers are little endian. There is no alignment padding.
The `ZTME` signature identifies native maps regardless of filename extension.

| Offset | Size | Meaning |
| ---: | ---: | --- |
| 0 | 4 | ASCII `ZTME` |
| 4 | 1 | Version (1) |
| 5 | 1 | Width (1–80) |
| 6 | 1 | Height (1–40) |
| 7 | 1 | Depth (4 or 8) |
| 8 | 1 | 4bpp palette bank (0–15); zero at 8bpp |
| 9 | 1 | Background encoding |
| 10 | 1 | Foreground encoding |
| 11 | 1 | Tileset reference byte length (1–127) |
| 12 | 1 | Palette reference byte length (0–127; 0 means built-in) |
| 13 | 1 | Reserved (zero) |
| 14 | 2 | Expected tileset count (1–512 at 4bpp, 1–256 at 8bpp) |
| 16 | 2 | Background fill tile ID |
| 18 | 4 | Linked tileset change stamp |
| 22 | 4 | Linked palette change stamp (0 for built-in) |
| 26 | variable | Tileset path, then palette path (no zero terminators) |
| after paths | variable | Background payload, then foreground payload |

Paths are printable ASCII, slash-separated and relative to the map directory.
`..` may reach a sibling directory but must not traverse above the drive root.
Drive-qualified and absolute asset references are invalid. Save As recomputes
relative paths; it does not copy assets. The change stamp is a two-sum byte
checksum, not authentication: process bytes in order, `a = (a + byte) mod
65536`, `b = (b + a) mod 65536` (both start at 0); serialize `a | (b << 16)`.

## Layers

Cells and masks are row-major, with the top-left cell first. Let `N` be
width × height and `B` be `ceil(N/8)`. Pack masks least-significant bit first.
The unused high bits in the final mask byte are zero. An ID sequence of
length `K` contains `K` low bytes followed by, only for 4bpp, `ceil(K/8)`
bytes holding the ninth bits in the same LSB-first order. Omitted cells have
no ID sequence entries. There is no trailing data.

| Code | Background | Foreground |
| ---: | --- | --- |
| 0 | No payload; all cells equal fill | No payload; all cells empty |
| 1 | `N` IDs | `N` IDs, all occupied |
| 2 | `B`-byte mask then IDs for set bits; other cells equal fill | `B`-byte occupancy mask then IDs for occupied cells |

The writer chooses masked background only when smaller than dense. No ID is
reserved for emptiness. At 8bpp a dense 20×10 map with both layers fully
populated has 400 bytes of layer data, versus 6,400 at 80×40. A blank map has
no layer data; a 10-cell deviation and 10 occupied cells use 820 layer bytes
at 8bpp, or 824 at 4bpp, at full dimensions. Add the header and reference bytes.

## Asset and raw compatibility

- `.zts`: raw 16×16 tiles, 128 bytes at 4bpp (high nibble first), 256 bytes
  at 8bpp. Tile IDs start at 0. A 4bpp map uses one bank for both layers.
- `.ztp`: 1–256 little-endian RGB565 words, overlaid on the default palette
  starting at index 0. Foreground pixel index 0 is transparent in composite.
- Raw `.ztm`: exactly `N` bytes per layer, no header, no palette-bank or
  occupancy bits. The optional byte marker only affects foreground import
  and export. The default export marker is 255; import is literal by default.
