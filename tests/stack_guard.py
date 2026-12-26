"""Place the canary beyond linked data, never over the active document."""
from pathlib import Path
import re


def guard_address(binary=Path(__file__).resolve().parents[1]/'bin/ztme.bin'):
    link_map = binary.with_suffix('.map').read_text()
    heap = int(re.search(r'^\s*([0-9a-fA-F]+)\s+s__HEAP\b', link_map, re.M)[1], 16)
    assert 0xc000 <= heap <= 0xfe00, hex(heap)
    return heap
