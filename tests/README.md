# Native UI feasibility preview

The scenarios use all four banked art pages, with 256 8bpp or 512 4bpp
patterns, plus mixed background/foreground occupancy across an 80×40 map.
The 8bpp fixture uses all 256 source palette entries. Native captures are
320×240 with a 320×200 active area, no rescaling. The F5 canvas frames are
also checked pixel-for-pixel against a separate Python RGB oracle.

Timing uses the emulator's T-states from entry to the key handler through
return to the next keyboard poll. It excludes PS/2 wire delivery (and includes
input dispatch work remaining in the current poll). Tests cover 118 arrows
per depth on the main canvas plus a queued UP/LEFT pair, held paint, layer
switch, picker and path-dialog return. The scripted guard samples are not
physical-board timings. Preserve guest checkpoints when inspecting memory:
ZealOS may remap the page holding document state while inside a syscall.

The preview has no real file I/O, menu, empty startup workflow, error or save
behavior. It uses generated art only. This is not the product regression.

# Product checks

The shipped editor is the default CMake target. The historic preview can be
reproduced exactly from commit `f01fb0a75cafa344912cbec88d6f2b267a12e154`;
`-DZTME_PREVIEW=ON` builds a feasibility variant from newer source as well.

`editor.py` stages the product in a temporary ROM disk and writes a separate
ZealFS v2 TF image per scenario. It checks the real VFS saves and exports by
parsing the resulting TF filesystem. `packagecheck.py` instead boots the
unmodified supplied ROM, installs only the ZIP entries to a private TF, and
launches the bundled demo from ZShell. `mapcheck.c` checks the portable native
codec and canonical-path routines with the host compiler inside ZDE.

`suite.py` boots the shipping executable from private TF volumes via ZShell at
both depths. It checks rendered pixels against known tile colors and independently
computes every pixel of the full-capacity F5 view, exercises all four visibility
masks, reads actual saved IDs and occupancy, checks cancellation/frame identity,
and measures dispatch-to-poll time and guard integrity. The rapid-key control
queues a horizontal and vertical make together. Short stamps separate Space make
and break without moving; held strokes move before break and check the next move.

## Run the editor tests

Build the editor using the [README](../README.md#install-and-build), then run the checks from the repository root.

```sh
zde exec sh -ec 'cc -std=c99 -Wall -Wextra -Werror -Isrc src/map.c src/paths.c tests/mapcheck.c -o /tmp/mapcheck && /tmp/mapcheck'
python3 tests/editor.py --rocket /path/to/zeal-sprite-editor/examples
python3 tests/suite.py
python3 tests/space.py
python3 tools/package.py zeal-tilemap-editor-tf.zip
python3 tests/packagecheck.py zeal-tilemap-editor-tf.zip
```

Run the Python emulator tests with
`zeal-stage`, `zeal-headless`, `$ZEAL_OS_ROM` and `$ZEAL_TF_BASE` available.
Tests write only isolated copies under `tests/out/`. The pinned ZealOS SDK is
`df2a2759cc7dc6c6debe999a23281cd1656bdf0e`, the VideoBoard SDK is
`4583a669ac24d50c27762debad36dfaf1f097bf5`, and the tested emulator is
zeal-headless 2.0.0-rc2.

## Keyboard platform observation

The tested PS/2 path delivers Space make and break but delivers only the
Backspace make when polled non-blocking between scan bytes. In the product,
Backspace therefore erases a single cell; hold Space with arrows to paint a
stroke. An earlier held-erase attempt incorrectly erased subsequently visited
background cells after releasing Backspace. This is why the product does not
arm a brush on Backspace.

To reproduce against the supplied ROM and zeal-headless 2.0.0-rc2 from the
project directory:

```sh
(cd tests/rawkeys && zde cmake)
work=$(mktemp -d)
zeal-stage tests/rawkeys/bin/rawkeys.bin "$work/rom.img"
cp "$ZEAL_TF_BASE" "$work/tf.img"
chmod u+w "$work/tf.img"
zeal-headless --isolated --rtc-start 946684800 --format=jsonl --strict \
  --rom "$work/rom.img" --tf "$work/tf.img" --map tests/rawkeys/bin/rawkeys.map \
  < tests/rawkeys.commands
```

The initial `FE 0A` is release of the shell's Enter. Space adds `20 FE 20`.
Backspace then adds `08` only (expected `08 FE 08`). This is an observation for
the installed ZealOS ROM built from `df2a2759cc7dc6c6debe999a23281cd1656bdf0e`;
physical hardware was not tested. See the pending ordinary-release branch
`_release_char_resume` in ZealOS `target/zeal8bit/keyboard/ps2.asm` for the
suspected cause. No dependency source was changed.

### Space tap regression

`python3 tests/space.py` uses the shipping binary from a private TF with the
stock ROM. At both depths and on both layers it checks that an unchanged tap
stays clean, that a changed tap edits only its origin, and that separated
RIGHT and DOWN move without painting. It checks visible pixels before, after
movement and after F2/reopen, plus complete saved IDs and FG occupancy.
`suite.py` retains the separated make/break and held-stroke controls, modal
cancellation, Backspace, and queued movement.

In the rejected candidate the stock PIO interrupt handler could see the
keyboard pin already deasserted during the Space release, leaving a partial
break and a stale stroke. The editor now maps display and art transfers into
user page 2 rather than masking interrupts while borrowing kernel page 0.
The screen transfer routines must stay in page 1 (checked after linking),
and the stack and hot rendering buffers in page 3. Transfers bounce buffers
that overlap page 2; they must not enter a syscall while that page is mapped.
The raw-key buffer-boundary issue is separate. This is emulator evidence,
not a claim about keyboard behavior on physical hardware.
