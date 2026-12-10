#!/usr/bin/env python3
"""rand_audit.py SESSION.LOG EXE [FIRST LAST]: the RC_RAND_AUDIT=1 lines of a run as a table by stream and caller.

Each [rand-audit] line is one caller's draws in one second: the stream (rand, RandomGet, RandomGetND, prand), the host
return address as an offset in the executable, the guest $ra and the count. The host offset is named from the
executable's symbols (nm); a call that came through a Thunk (guest code calling a native function) is named by the
recompiled guest function holding $ra instead. FIRST LAST: only the audit's seconds FIRST..LAST (for a race's seconds).
Prints per caller the draws, and draws per second of game time (the [rand-audit-sec] lines' game ms over the same
seconds), so runs at different frame rates compare directly.
"""
import bisect
import re
import subprocess
import sys
from collections import defaultdict


def symbols(exe):
    out = subprocess.run(['nm', '-C', exe], capture_output=True, text=True, errors='replace').stdout
    host, guest = [], []
    for line in out.splitlines():
        parts = line.split(' ', 2)
        if len(parts) < 3 or not parts[0] or parts[1] not in ('T', 't') or parts[2].startswith('.text'):
            continue
        address, name = int(parts[0], 16), parts[2]
        host.append((address, name))
        m = re.match(r'(\w+)_0x([0-9a-f]+)\(', name)
        if m:
            guest.append((int(m.group(2), 16), m.group(1)))
    host.sort()
    guest.sort()
    return host, guest


def lookup(table, address):
    i = bisect.bisect_right(table, (address, '￿')) - 1
    return table[i][1] if i >= 0 else '?'


def short(name):
    name = name.replace('(anonymous namespace)::', '').replace('rc::', '')
    return re.sub(r'[(].*', '', name)


def main():
    log, exe = sys.argv[1], sys.argv[2]
    first, last = (int(sys.argv[3]), int(sys.argv[4])) if len(sys.argv) > 4 else (0, 1 << 30)
    host, guest = symbols(exe)
    base = 0x140000000
    counts = defaultdict(int)
    game_ms = 0
    for line in open(log, errors='replace'):
        if line.startswith('[rand-audit-sec]'):
            f = line.split()
            if first <= int(f[1]) <= last:
                game_ms += max(0, int(f[-1]))
        elif line.startswith('[rand-audit]'):
            f = line.split()
            sec, stream, off, ra, n = int(f[1]), f[2], int(f[3], 16), int(f[4], 16), int(f[5])
            if not first <= sec <= last:
                continue
            name = short(lookup(host, base + off))
            if 'Thunk<' in name or 'guest_call' in name:
                # 0xfffffff0: guest_call's return address, a native caller (MainSetCars and the demo choice call
                # rand through guest_call)
                caller = 'a native guest_call' if ra == 0xfffffff0 else lookup(guest, ra)
                name = f'guest {caller} (via {name[:40]})'
            counts[(stream, name)] += n
    secs = game_ms / 1000.0
    print(f'{log}: seconds {first}..{last if last < (1 << 30) else "end"}, {secs:.1f} s of game time')
    for (stream, name), n in sorted(counts.items(), key=lambda kv: (kv[0][0], -kv[1])):
        rate = n / secs if secs > 0 else 0.0
        print(f'{stream:12} {n:9} {rate:9.2f}/s  {name}')


if __name__ == '__main__':
    main()
