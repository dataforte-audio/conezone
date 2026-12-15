#!/usr/bin/env python3
"""
Checks that every port group the plugin exposes gets a jack in the modgui.

mod-ui draws a port jack only for a `{{#effect.ports.<kind>.<direction>}}`
section in the modgui's icon.html; it never adds jacks on its own. A plugin
with an LV2 MIDI port (atom:AtomPort + midi:MidiEvent) but an audio-only
icon template therefore shows no MIDI jack at all, while other hosts (Carla)
show the real port set. This guards the modgui against that.

The icon template may declare sections for port groups the plugin does not
have (they render nothing); what must never happen is a port group with no
section, or a section with the wrong mod-ui role.

usage: modgui_ports_check.py <plugin.ttl> <modgui/icon.html>
"""

import re
import sys

# mod-ui's [mod-role] for each port group (html/js/modgui.js)
ROLE = {
    ("audio", "input"): "input-audio-port",
    ("audio", "output"): "output-audio-port",
    ("midi", "input"): "input-midi-port",
    ("midi", "output"): "output-midi-port",
    ("cv", "input"): "input-cv-port",
    ("cv", "output"): "output-cv-port",
}


def port_blocks(ttl):
    """Yield the balanced [...] body of every port (blocks carrying lv2:index)."""
    for start, ch in enumerate(ttl):
        if ch != "[":
            continue
        depth, i = 0, start
        while i < len(ttl):
            if ttl[i] == "[":
                depth += 1
            elif ttl[i] == "]":
                depth -= 1
                if depth == 0:
                    break
            i += 1
        body = ttl[start:i + 1]
        if "lv2:index" in body and "lv2:symbol" in body:
            yield body


def ttl_groups(ttl):
    counts = {}
    for body in port_blocks(ttl):
        direction = ("input" if "lv2:InputPort" in body else
                     "output" if "lv2:OutputPort" in body else None)
        if direction is None:
            continue
        if "lv2:AudioPort" in body:
            kind = "audio"
        elif "lv2:CVPort" in body:
            kind = "cv"
        elif "atom:AtomPort" in body and "midi:MidiEvent" in body:
            kind = "midi"
        else:
            continue
        counts[(kind, direction)] = counts.get((kind, direction), 0) + 1
    return counts


def template_groups(html):
    found = {}
    for kind, direction, body in re.findall(
            r"\{\{#effect\.ports\.(\w+)\.(\w+)\}\}(.*?)\{\{/effect\.ports\.\1\.\2\}\}",
            html, re.S):
        found[(kind, direction)] = body
    return found


def main():
    if len(sys.argv) != 3:
        print("usage: modgui_ports_check.py <plugin.ttl> <modgui/icon.html>")
        return 2
    ttl, html = open(sys.argv[1]).read(), open(sys.argv[2]).read()
    ports, jacks = ttl_groups(ttl), template_groups(html)

    failed = False
    for group in sorted(ports):
        kind, direction = group
        count = ports[group]
        body = jacks.get(group)
        role = ROLE[group]
        name = "%s %s" % (kind, direction)

        if body is None:
            print("FAIL: plugin has %d %s port(s) but the modgui declares no jack"
                  % (count, name))
            failed = True
        elif 'mod-role="%s"' % role not in body:
            print("FAIL: %s jack has the wrong mod-role (expected %s)" % (name, role))
            failed = True
        elif 'mod-port-symbol="{{symbol}}"' not in body:
            print("FAIL: %s jack is not bound to the port symbol" % name)
            failed = True
        else:
            print("ok: %d %s port(s) -> mod-role=%s" % (count, name, role))

    print("%s: modgui jacks match the plugin's port groups" % ("PASS" if not failed else "FAIL"))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
