#!/usr/bin/env python3
"""Compares two RC_PAD_TRACE files (or, with --card, two RC_CARD_TRACE files). PADS_CARD_DESIGN.md 5.1 and 5.2.

    pad_trace_diff.py A.trace B.trace [--align frame|field|first-input] [--from N] [--to N] [--show N] [--strict]
    pad_trace_diff.py --card A.trace B.trace [--no-collapse] [--ops] [--show N]
    pad_trace_diff.py --summary A.trace...

Pad traces (runtime/ps2_io_trace.h) are cut into logic frames: an "F <frame> <field>" line, then the snapshot (the
libpad calls InputSnapshot makes and the game's state line "S ..."), then the reads after it (the menus' pad checks,
PlayerGetInput's scePadInfoPressMode and its throttle reads "T ..."). Compared:
- the snapshots frame by frame, content only (the frame and field numbers say where a frame is, not what it holds):
  --align frame        frame n of A against frame n of B (the default);
  --align field        the frame that began in field f of A against the one in field f of B;
  --align first-input  frame n of A against frame n + d of B, d chosen so that the first frame whose pad bytes show a
                       button lines up (for runs whose boot took a different number of frames);
- the reads after the snapshots as one sequence over the frames compared: per frame each distinct line once, frames
  without reads left out, consecutive identical frames kept once. A race's logic ticks follow the fields elapsed, so
  how many fall in a given snapshot frame changes from run to run while the values read do not. --strict compares
  them frame by frame instead.
Card traces: the frame and field stamps are dropped and, unless --no-collapse, consecutive identical lines are kept
once (the number of idle polls follows the wall clock), then the two sequences are compared. --ops also drops the
status polls (sceMcGetInfo, sceMcSync): where they fall between the commands follows the wall clock of a run driven
by PS2X_PAD_LIVE, while each command's own result (cmd=, res=, data hashes) stays on its line.
Exit status 0 when identical, 1 when not, 2 on a usage error.
"""
import argparse
import difflib
import sys


class Frame:
    def __init__(self, number, field):
        self.number = number
        self.field = field
        self.snapshot = []  # up to and with the S line
        self.after = []     # after it
        self.closed = False


def read_pad(path):
    frames = [Frame(0, 0)]  # frame 0: calls before the first logic frame (boot)
    with open(path, encoding='ascii', errors='replace') as f:
        for line in f:
            line = line.rstrip('\n')
            if not line or line.startswith('#'):
                continue
            frame = frames[-1]
            if line.startswith('F '):
                _, number, field = line.split()
                frames.append(Frame(int(number), int(field)))
            elif frame.closed:
                frame.after.append(line)
            else:
                frame.snapshot.append(line)
                frame.closed = line.startswith('S ')
    return frames


def first_input(frames):
    # The first frame whose scePadRead bytes have a button down (bytes 2-3 below ff ff: active low).
    for i, frame in enumerate(frames):
        for line in frame.snapshot:
            if line.startswith('C scePadRead '):
                data = line.split()[-1]
                if len(data) == 64 and data[4:8] != 'ffff':
                    return i
    return None


def collapse(lines):
    out = []
    for line in lines:
        if not out or out[-1] != line:
            out.append(line)
    return out


def after_sequence(frames):
    # Each frame's reads after its snapshot, a line read again in the frame kept once; frames without reads left out;
    # then consecutive identical groups kept once.
    groups = []
    for lines in frames:
        unique = ' | '.join(dict.fromkeys(lines))
        if unique:
            groups.append(unique)
    return collapse(groups)


def summary(path):
    frames = read_pad(path)
    calls = {}
    states = set()
    throttle = 0
    for frame in frames:
        for line in frame.snapshot + frame.after:
            if line.startswith('C '):
                name = line.split()[1]
                calls[name] = calls.get(name, 0) + 1
            elif line.startswith('S '):
                states.add(line)
            elif line.startswith('T '):
                throttle += 1
    print(f'{path}: {len(frames) - 1} logic frames, fields {frames[1].field if len(frames) > 1 else 0}'
          f'-{frames[-1].field}, {len(states)} distinct states, {throttle} throttle reads, first input frame '
          f'{frames[first_input(frames) or 0].number}')
    for name in sorted(calls):
        print(f'  {name:24s} {calls[name]}')


def diff_pad(a_path, b_path, align, start, end, show, strict):
    a, b = read_pad(a_path), read_pad(b_path)
    if align == 'field':
        b_by_field = {frame.field: i for i, frame in enumerate(b)}
        pairs = [(i, b_by_field.get(frame.field)) for i, frame in enumerate(a)]
    else:
        offset = 0
        if align == 'first-input':
            fa, fb = first_input(a), first_input(b)
            if fa is None or fb is None:
                print('no input in one of the traces; aligning by frame')
            else:
                offset = fb - fa
                print(f'first input: frame {a[fa].number} in A, {b[fb].number} in B (offset {offset})')
        pairs = [(i, i + offset if 0 <= i + offset < len(b) else None) for i in range(len(a))]
    compared = differing = missing = 0
    shown = 0
    after_a, after_b = [], []
    for ia, ib in pairs:
        fa = a[ia]
        if fa.number < start or (end is not None and fa.number > end):
            continue
        if ib is None or ia == len(a) - 1 or ib == len(b) - 1:  # each trace's last frame may be cut by the exit
            missing += 1
            continue
        fb = b[ib]
        compared += 1
        after_a.append(fa.after)
        after_b.append(fb.after)
        lines_a = fa.snapshot + (fa.after if strict else [])
        lines_b = fb.snapshot + (fb.after if strict else [])
        if lines_a != lines_b:
            differing += 1
            if shown < show:
                shown += 1
                print(f'--- frame {fa.number} (field {fa.field}) in A vs frame {fb.number} (field {fb.field}) in B')
                for line in difflib.unified_diff(lines_a, lines_b, 'A', 'B', lineterm='', n=1):
                    print('  ' + line[:200])
    print(f'{a_path}: {len(a) - 1} frames; {b_path}: {len(b) - 1} frames; aligned by {align}: {compared} compared, '
          f'{differing} snapshots differ{" (with the reads after them)" if strict else ""}, {missing} without a partner')
    same = differing == 0 and compared > 0
    if not strict:
        seq_a, seq_b = after_sequence(after_a), after_sequence(after_b)
        lines = list(difflib.unified_diff(seq_a, seq_b, 'A', 'B', lineterm='', n=2))
        for line in lines[:show * 10]:
            print('  ' + line[:200])
        print(f'reads after the snapshots: {sum(map(len, after_a))} and {sum(map(len, after_b))} lines, '
              f'{len(seq_a)} and {len(seq_b)} groups: {"identical" if not lines else "different"}')
        same = same and not lines
    return same


POLLS = ('sceMcGetInfo ', 'sceMcSync ')


def read_card(path, keep_repeats, ops=False):
    out = []
    with open(path, encoding='utf-8', errors='replace') as f:
        for line in f:
            line = line.rstrip('\n')
            if not line or line.startswith('#'):
                continue
            parts = line.split(' ', 3)
            if parts[0] == 'M' and len(parts) == 4:
                line = parts[3]
            if ops and line.startswith(POLLS):
                continue
            out.append(line)
    return out if keep_repeats else collapse(out)


def diff_card(a_path, b_path, keep_repeats, show, ops=False):
    a, b = read_card(a_path, keep_repeats, ops), read_card(b_path, keep_repeats, ops)
    lines = list(difflib.unified_diff(a, b, 'A', 'B', lineterm='', n=2))
    for line in lines[:show * 10]:
        print('  ' + line[:240])
    print(f'{a_path}: {len(a)} calls; {b_path}: {len(b)} calls{"" if keep_repeats else " (repeats kept once)"}{" (polls dropped)" if ops else ""}: '
          f'{"identical" if not lines else "different"}')
    return not lines


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('traces', nargs='+')
    parser.add_argument('--card', action='store_true', help='compare two RC_CARD_TRACE files')
    parser.add_argument('--summary', action='store_true', help='summarise pad traces')
    parser.add_argument('--align', choices=('frame', 'field', 'first-input'), default='frame')
    parser.add_argument('--from', dest='start', type=int, default=0, help="A's first frame compared")
    parser.add_argument('--to', dest='end', type=int, default=None, help="A's last frame compared")
    parser.add_argument('--show', type=int, default=5, help='differences printed')
    parser.add_argument('--strict', action='store_true', help='pad: the reads after each snapshot frame by frame too')
    parser.add_argument('--no-collapse', action='store_true', help='card: keep repeated lines')
    parser.add_argument('--ops', action='store_true', help='card: drop the status polls (GetInfo, Sync)')
    args = parser.parse_args()
    if args.summary:
        for path in args.traces:
            summary(path)
        return 0
    if len(args.traces) != 2:
        parser.print_usage()
        return 2
    if args.card:
        same = diff_card(args.traces[0], args.traces[1], args.no_collapse, args.show, args.ops)
    else:
        same = diff_pad(args.traces[0], args.traces[1], args.align, args.start, args.end, args.show, args.strict)
    return 0 if same else 1


if __name__ == '__main__':
    sys.exit(main())
