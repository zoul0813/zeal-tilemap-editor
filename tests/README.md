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
