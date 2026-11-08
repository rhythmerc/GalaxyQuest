#!/usr/bin/env python3
"""The camera tweaks' overlay (vr_camera.txt) as it stood at a mark of a replay.

A replay keeps the overlay as it was when recording began; edits made in the
camera editor later in the session are only in its log ("vr tweak: ..."
lines).  This applies them, up to the mark, to the replay's copy, as the
game's writeOverlay does (a line replaces the one for the same place and
group; "<group> cleared" removes it), and prints the result.

    tools/overlay_at.py out/replays/<folder> <mark number> > overlay.txt
    tools/replay.sh out/replays/<folder> MARK=<n> PETARI_VRCAMERA=overlay.txt
"""
import re
import sys

GROUPS = [("tower", "tower"), ("fixed-view", "view"), ("fixed-pose", "view"), ("view", "view"), ("level", "level"),
          ("planet", "planet"), ("demo", "demo"), ("zoom", "zoom"), ("cutaway", "cutaway"), ("flight", "flight"),
          ("offset", "offset"), ("turn", "turn"), ("tilt", "tilt"), ("world", "world")]


def group_of(behaviour):
    for prefix, group in GROUPS:
        if behaviour.startswith(prefix):
            return group
    return ""


def split(line):
    """(place key, group) of an overlay line, or None for comments."""
    parts = line.split()
    if len(parts) < 4 or line.lstrip().startswith("#"):
        return None
    return " ".join(parts[:3]), group_of(parts[3])


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    folder, mark = sys.argv[1], int(sys.argv[2])
    lines = open(f"{folder}/vr_camera.txt", encoding="utf-8", errors="replace").read().splitlines()
    log = open(f"{folder}/log.txt", encoding="utf-8", errors="replace").read().splitlines()
    found = False
    for entry in log:
        if re.search(rf"replay: mark {mark} at frame", entry):
            found = True
            break
        m = re.match(r"\S+ vr tweak: (\S+ \S+ \S+) (.*)$", entry)
        if not m or m.group(2).startswith(("no overlay", "cannot write")):
            continue
        key, rest = m.group(1), m.group(2)
        cleared = re.fullmatch(r"(\S+) cleared", rest)
        group = cleared.group(1) if cleared else group_of(rest)
        lines = [l for l in lines if split(l) != (key, group)]
        if not cleared:
            lines.append(f"{key} {rest}")
    if not found:
        sys.exit(f"no mark {mark} in {folder}/log.txt")
    print("\n".join(lines))


if __name__ == "__main__":
    main()
