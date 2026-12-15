#!/usr/bin/env python3
"""Remove host-visible state from the generated LV2 preset table.

DPF writes every host-readable state key into `presets.ttl`, including the two
impulse-response slots. Those are `atom:Path` parameters filled with the empty
default, and an empty path is not a valid atom:Path: lilv (and therefore jalv,
Ardour, Carla and mod-ui) refuses the whole preset when it tries to map it.

The IR files are user state, not part of a preset, so the preset table keeps
only the port values. The pedalboard/project state (saved by the host) still
carries the files.

usage: tools/strip_preset_state.py <bundle>/presets.ttl
"""

import re
import sys


def main() -> int:
    if len(sys.argv) != 2:
        print(__doc__)
        return 2
    path = sys.argv[1]
    with open(path) as f:
        text = f.read()

    # state:state [ ... ] ;   (the block DPF adds per preset)
    stripped, n = re.subn(r"\n\s*state:state\s*\[[^\]]*\]\s*;\n", "\n", text)

    if n == 0:
        print(f"{path}: no state blocks to strip")
        return 0

    with open(path, "w") as f:
        f.write(stripped)
    print(f"{path}: dropped {n} preset state block(s) (IR files are host state)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
