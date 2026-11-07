#!/usr/bin/env python3
"""Where a session went, for choosing camera tweaks (docs/TECHNICAL.md,
"Camera tweaks").

    tools/camera_survey.py <replay folder or log file> [--stage NAME] [--out FILE]

Reads the game's "vr context" lines (GameScene logs one each time where Mario
is, or what applies there, has held for half a second) and its marks ("vr
event: mark at"), from a recording's log.txt (the headset's, pulled with
tools/headset.sh pull-replay) or a desktop run's run.txt, and prints, per
stage and zone, each camera area: the time spent there, the game camera's
types, the kinds of gravity Mario stood in, the small planet view's radius
and the camera tweaks applied; then the marks with where each was made.
Markdown, to stdout or --out.

A recording made before these lines existed: replay it on the desktop first
(tools/replay.sh <folder> NAME=x PETARI_FAST_UNTIL=end PETARI_EXIT_AT=end+1
EXPECT=end) and survey out/scn/x/run.txt.
"""
import argparse
import os
import re
import sys
from collections import OrderedDict

CONTEXT = re.compile(r"vr context: frame (\d+): (.*)$")
MARK = re.compile(r"(?:replay: mark (\d+) at frame (\d+))|(?:vr event: mark at (.*)$)")
TEXT = re.compile(
    r"^(?P<stage>\S+) / (?P<zone>\S+) / (?P<area>\S+); camera (?P<carea>\S+) (?P<ctype>\S+) \((?P<czone>[^)]*)\); "
    r"(?P<gravity>\S+) gravity(?:, small planet r (?P<radius>\d+))?; tweaks: (?P<tweaks>.*)$")


def parse(path):
    contexts, marks = [], []
    pending_mark = None
    with open(path, encoding="utf-8", errors="replace") as f:
        for line in f:
            line = line.rstrip("\n")
            m = CONTEXT.search(line)
            if m:
                t = TEXT.match(m.group(2))
                if t:
                    contexts.append((int(m.group(1)), t.groupdict()))
                continue
            m = MARK.search(line)
            if m:
                if m.group(1):
                    pending_mark = int(m.group(1))
                else:
                    marks.append((pending_mark, m.group(3)))
                    pending_mark = None
    return contexts, marks


def survey(contexts, stage_filter):
    # stage -> zone -> area -> stats
    table = OrderedDict()
    for i, (frame, c) in enumerate(contexts):
        end = contexts[i + 1][0] if i + 1 < len(contexts) else frame + 60
        seconds = max(0, end - frame) / 60.0
        if stage_filter and c["stage"] != stage_filter:
            continue
        zones = table.setdefault(c["stage"], OrderedDict())
        areas = zones.setdefault(c["zone"], OrderedDict())
        a = areas.setdefault(c["area"], {"seconds": 0.0, "types": OrderedDict(), "gravity": OrderedDict(), "radius": set(), "tweaks": OrderedDict()})
        a["seconds"] += seconds
        if c["ctype"] != "-":
            a["types"][c["ctype"]] = a["types"].get(c["ctype"], 0.0) + seconds
        a["gravity"][c["gravity"]] = a["gravity"].get(c["gravity"], 0.0) + seconds
        if c["radius"]:
            a["radius"].add(int(c["radius"]))
        for tweak in [t.strip() for t in c["tweaks"].split(",")]:
            if tweak and tweak != "none":
                a["tweaks"][tweak] = True
    return table


def ranked(d):
    return ", ".join(k for k, _ in sorted(d.items(), key=lambda kv: -kv[1])) or "-"


def report(path, table, marks, out):
    out.write(f"# Camera survey: {path}\n\n")
    for stage, zones in table.items():
        total = sum(a["seconds"] for areas in zones.values() for a in areas.values())
        out.write(f"## {stage} ({total:.0f} s)\n\n")
        out.write("| Zone | Area | Time | Game camera | Gravity | Small planet r | Tweaks |\n|---|---|---|---|---|---|---|\n")
        for zone, areas in zones.items():
            for area, a in areas.items():
                radius = ", ".join(str(r) for r in sorted(a["radius"])) or "-"
                out.write(f"| {zone} | {area} | {a['seconds']:.0f} s | {ranked(a['types'])} | {ranked(a['gravity'])} | {radius} | "
                          f"{', '.join(a['tweaks']) or '-'} |\n")
        out.write("\n")
    if marks:
        out.write("## Marks\n\n")
        for n, where in marks:
            out.write(f"- mark {n if n is not None else '?'}: {where}\n")
        out.write("\n")


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("source", help="a replay folder (its log.txt) or a log file")
    ap.add_argument("--stage", help="only this stage")
    ap.add_argument("--out", help="write the report here instead of stdout")
    args = ap.parse_args()
    path = args.source
    if os.path.isdir(path):
        path = os.path.join(path, "log.txt")
    if not os.path.isfile(path):
        sys.exit(f"no log at {path}")
    contexts, marks = parse(path)
    if not contexts:
        sys.exit(f"no 'vr context' lines in {path} (a recording older than them: see --help)")
    table = survey(contexts, args.stage)
    out = open(args.out, "w") if args.out else sys.stdout
    report(path, table, marks, out)
    if args.out:
        out.close()
        print(f"wrote {args.out}")


if __name__ == "__main__":
    main()
