#!/usr/bin/env python3
"""Reads a replay's tape (port/replay.h; platform/src/port/replay.cpp).

  tools/tape.py <replay folder or tape.bin>                 summary: frames, syncs, marks
  tools/tape.py <tape> frames <first> [<last>]              each frame's records
  tools/tape.py <tape> marks                                the marks and the frames they are at
"""
import os
import struct
import sys

IDS = {1: 'pad0', 2: 'pad1', 3: 'pad2', 4: 'pad3', 8: 'skip_a', 9: 'diorama', 10: 'screen_effects', 11: 'cull_view',
       12: 'move_axes', 13: 'pointer_in_world', 14: 'pointer_ray', 15: 'target_ray', 16: 'dome_grab', 17: 'cursor_hidden',
       18: 'skip_take', 19: 'skip_fast_forward', 20: 'skip_interrupt', 21: 'pause_request', 22: 'camera_inverted', 23: 'real_a'}
PAD = struct.Struct('<iIff3f3fi3fiffff')  # PortPadState


def load(path):
    if os.path.isdir(path):
        path = os.path.join(path, 'tape.bin')
    data = open(path, 'rb').read()
    if data[:8] != b'GQTAPE01':
        sys.exit(f'{path}: not a tape')
    frames = [[]]
    last = {}
    p = 8
    while p + 8 <= len(data):
        tag, rid, size, ret = struct.unpack_from('<BBHi', data, p)
        p += 8
        body = data[p:p + size]
        p += size
        if len(body) < size:
            break
        tag = chr(tag)
        if tag == 'F':
            frames.append([])
            continue
        if tag == 'V':
            last[rid] = body
        elif tag == 'R':
            tag, body = 'V', last.get(rid, b'')
        frames[-1].append((tag, rid, ret, body))
    return frames


def describe(rec):
    tag, rid, ret, body = rec
    if tag == 'V':
        name = IDS.get(rid, f'id{rid}')
        if rid in (1, 2, 3, 4) and len(body) == PAD.size:
            v = PAD.unpack(body)
            return f'{name}: {"on" if v[0] else "off"} buttons {v[1]:04x} stick {v[2]:+.2f},{v[3]:+.2f} pointer {"on" if v[13] else "off"} {v[14]:+.2f},{v[15]:+.2f}'
        if len(body) == 4:
            return f'{name} = {struct.unpack("<i", body)[0]}'
        floats = struct.unpack(f'<{len(body) // 4}f', body)
        return f'{name} -> {ret} [' + ' '.join(f'{f:.3g}' for f in floats) + ']'
    if tag == 'S':
        return f'sync {body.decode(errors="replace")}'
    if tag == 'P':
        return 'mario %.1f %.1f %.1f' % struct.unpack('<3f', body)
    if tag == 'M':
        return 'MARK'
    if tag == 'O':
        v = struct.unpack(f'<{len(body) // 4}f', body)  # PortReplayPose
        return 'pose head %.2f %.2f %.2f aim %.2f %.2f %.2f -> %.2f %.2f %.2f grip %.2f' % (v[0], v[1], v[2], v[7], v[8], v[9], v[10], v[11], v[12], v[13])
    if tag == 'E':
        return f'setting {body[4:].decode(errors="replace")} = {struct.unpack_from("<f", body)[0]:g}'
    return f'{tag} {rid} ({len(body)} bytes)'


def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    frames = load(sys.argv[1])
    cmd = sys.argv[2] if len(sys.argv) > 2 else 'summary'
    if cmd == 'frames':
        a = int(sys.argv[3])
        b = int(sys.argv[4]) if len(sys.argv) > 4 else a
        for i in range(a, min(b, len(frames) - 1) + 1):
            print(f'frame {i}')
            for r in frames[i]:
                print('  ' + describe(r))
    elif cmd == 'marks':
        n = 0
        for i, f in enumerate(frames):
            for r in f:
                if r[0] == 'M':
                    n += 1
                    print(f'mark{n}: frame {i} ({i / 60:.1f} s)')
    else:
        syncs = [(i, r[3].decode(errors='replace')) for i, f in enumerate(frames) for r in f if r[0] == 'S']
        marks = sum(1 for f in frames for r in f if r[0] == 'M')
        print(f'{len(frames) - 1} frames ({(len(frames) - 1) / 60:.1f} s at 60 Hz), {len(syncs)} sync points, {marks} marks')
        for i, name in syncs:
            print(f'  sync {name} at frame {i}')


if __name__ == '__main__':
    main()
