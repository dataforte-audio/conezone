#!/usr/bin/env python3
"""Generate the website fragment's hero image and preset table.

The plugin's page lives in `site/`; this script keeps the parts that can rot
in sync with the parts that cannot:

  * `site/images/hero.png` — the plugin at its default settings
  * `site/presets.json`    — names, sources and stored values

The hero is rendered by `build/render_modgui --preview`, the same artwork the
cairo UI and the modgui use, so a screenshot can never show a control the
plugin does not have. Presets are listed as a table rather than rendered one
image each: a screenshot per preset costs megabytes to say what a row of
numbers says exactly.

`--check` compares a digest of the inputs with `site/.render-stamp` —
platform-independent, and it needs no renderer, so CI can run it anywhere.

Usage:
    python3 tools/gen_site.py           # regenerate site/
    python3 tools/gen_site.py --check   # verify site/ matches its inputs
"""

import hashlib
import json
import subprocess
import sys
from pathlib import Path

# ---- configuration for this plugin ----
CONFIG = {
    "presets": "presets/conezone.json",
    "artwork": "plugins/ConeZone/Artwork.hpp",
    "renderer_source": "tools/render_modgui.cpp",
    "generator": "tools/gen_site.py",
    "hero_scale": 1.5,
    "max_presets": 24,
    # Parameter prefixes that are implementation detail rather than knobs.
    # The two IR slots are host state, not presets, so they never appear.
    "hidden_prefixes": [],
}
# ---------------------------------------

ROOT = Path(__file__).resolve().parent.parent
SITE = ROOT / "site"
IMAGES = SITE / "images"
RENDER = ROOT / "build" / "render_modgui"
PRESETS_SRC = ROOT / CONFIG["presets"]
PRESETS_OUT = SITE / "presets.json"
STAMP = SITE / ".render-stamp"

# Presets with many parameters would fill the table with numbers, so long
# parameter lists show only the values that differ from the defaults.
ALL_VALUES_LIMIT = 8
DELTA_VALUES_LIMIT = 10


def input_digest() -> str:
    digest = hashlib.sha256()
    for key in ("artwork", "renderer_source", "presets", "generator"):
        rel = Path(CONFIG[key])
        digest.update(rel.as_posix().encode())
        digest.update((ROOT / rel).read_bytes())
    digest.update(f"{CONFIG['hero_scale']:g}/{CONFIG['max_presets']}".encode())
    return digest.hexdigest()[:16]


def render(out: Path, scale: float, values: list[float]) -> None:
    out.parent.mkdir(parents=True, exist_ok=True)
    cmd = [str(RENDER), "--preview", str(out), f"{scale:g}", *[f"{v:g}" for v in values]]
    subprocess.run(cmd, check=True, cwd=ROOT)


def tidy(value: float):
    """Round away float noise; the presets store 5.039370078740157 for 5.04."""
    value = round(value, 3)
    return int(value) if value == int(value) else value


def shown_values(parameters, values, defaults):
    """What the table prints: all knobs, or the changes on a big panel."""
    visible = [p for p in parameters if not p.startswith(tuple(CONFIG["hidden_prefixes"]))]
    if len(parameters) <= ALL_VALUES_LIMIT:
        chosen = visible
    else:
        chosen = [p for p in visible if values[p] != defaults[p]][:DELTA_VALUES_LIMIT]
    return {p: tidy(values[p]) for p in chosen}


def build(dest: Path) -> list[Path]:
    source = json.loads(PRESETS_SRC.read_text())
    parameters = source["parameters"]
    defaults = {p: float(source["defaults"][p]) for p in parameters}

    hero = dest / "images" / "hero.png"
    render(hero, CONFIG["hero_scale"], [defaults[p] for p in parameters])

    table = []
    for preset in source["presets"][: CONFIG["max_presets"]]:
        values = {p: float(preset["values"][p]) for p in parameters}
        entry = {"name": preset["name"], "values": shown_values(parameters, values, defaults)}
        if preset.get("artist"):
            entry["artist"] = preset["artist"]
        songs = preset.get("songs") or []
        if songs:
            entry["song"] = songs[0] if len(songs) == 1 else ", ".join(songs[:2])
        if preset.get("source"):
            entry["source"] = preset["source"]
        table.append(entry)

    PRESETS_OUT.write_text(json.dumps(table, indent=2, ensure_ascii=False) + "\n")
    STAMP.write_text(f"{input_digest()}\n")
    return [hero, PRESETS_OUT, STAMP]


def check() -> int:
    problems = []

    committed = STAMP.read_text().strip() if STAMP.exists() else None
    if committed != input_digest():
        problems.append(f"site/.render-stamp is {committed or 'missing'}, inputs are now {input_digest()}")

    if not (SITE / "images" / "hero.png").exists():
        problems.append("site/images/hero.png is missing")

    if not PRESETS_OUT.exists():
        problems.append("site/presets.json is missing")

    if problems:
        print("site/ is out of date — run `make site` and commit:")
        for problem in problems:
            print(f"  {problem}")
        return 1

    print(f"site/ is up to date ({input_digest()})")
    return 0


def main() -> int:
    if "--check" in sys.argv[1:]:
        return check()

    if not RENDER.exists():
        sys.exit(f"{RENDER} is missing — run `make build/render_modgui` first")

    IMAGES.mkdir(parents=True, exist_ok=True)
    build(SITE)
    print(f"wrote site/images/hero.png, site/presets.json and site/.render-stamp")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
