#!/usr/bin/env python3
"""Writes the table that turns the Europe disc's executable into the USA one's layout (ONE_VERSION_DESIGN.md).

Usage: tools/disc_table.py [out]        default decomp/rc_disc_table.inc; needs both executables (tools/setup)
       tools/disc_table.py --check      the table's result against the USA executable, and its size

The program is compiled for the USA executable's addresses. A Europe disc's has the same data, moved (NOTES.md "Europe
version"), so its image is made from: the USA program headers; runs to copy from the Europe file (most of it); and the words
that are still different then, almost all of them pointers. With the table applied every byte of data is the USA
executable's, except the memory card names (KEEP), which stay the disc's own so that its saves are found. The code is left out: the
program has its own.

The table holds addresses, sizes and those few values: no game data.
"""
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import rcelf  # noqa: E402

OUT = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), 'decomp', 'rc_disc_table.inc')
KEEP = ('revolt2ProductId', 'revolt2GameId', 'revolt2TrackId')


def headers(path):
    data = open(path, 'rb').read()
    entry, phoff = struct.unpack_from('<II', data, 0x18)
    size, count = struct.unpack_from('<HH', data, 0x2a)
    return data, entry, [struct.unpack_from('<8I', data, phoff + i * size) for i in range(count)]


def image(path):
    """The loaded bytes by address (words), and the file offset of each segment."""
    data, entry, phs = headers(path)
    segs = [(p[2], p[4], p[5], p[1], p[6]) for p in phs if p[0] == 1]  # vaddr, filesz, memsz, offset, flags
    return data, entry, segs


def build():
    usa, eu = rcelf.Elf(rcelf.game_elf('usa')), rcelf.Elf(rcelf.game_elf('eu'))
    du, entry_u, segs_u = image(rcelf.game_elf('usa'))
    de, entry_e, segs_e = image(rcelf.game_elf('eu'))
    m, lit4 = rcelf.VersionMap(usa, eu), rcelf.lit4_map(usa, eu)
    text = next(s for s in usa.sections if s.name == '.text')
    keep = set()
    for name in KEEP:
        s = next(s for s in usa.symbols if s.name == name)
        keep.update(range(s.value, s.value + s.size, 4))

    def at(data, segs, a):
        for v, fs, ms, off, _ in segs:
            if v <= a < v + fs:
                return off + a - v
        return None

    runs, words = [], []
    for v, fs, ms, off, _ in segs_u:
        a = max(v, text.end + 3 & ~3) if v <= text.addr < v + fs else v
        shift = None
        while a < v + fs:
            want = du[off + a - v:off + a - v + 4]
            if want == b'\0\0\0\0':
                src = None if shift is None else at(de, segs_e, a + shift)
                if src is not None and de[src:src + 4] == want:
                    pass
                else:  # (nothing to copy: the image starts as zeroes)
                    shift = None
                    a += 4
                    continue
            mapped = lit4[a] if a in lit4 else m.map(a)[0]
            if mapped is not None and a in keep:
                shift = mapped - a
            else:
                for s in ([shift] if shift is not None else []) + ([mapped - a] if mapped is not None else []):
                    src = at(de, segs_e, a + s)
                    if src is not None and de[src:src + 4] == want:
                        shift = s
                        break
                else:
                    words.append((a, struct.unpack('<I', want.ljust(4, b'\0'))[0]))
                    if shift is None and mapped is not None:
                        shift = mapped - a
            n = min(4, v + fs - a)
            if shift is not None and at(de, segs_e, a + shift) is not None:
                if runs and runs[-1][0] + runs[-1][2] == a and runs[-1][1] - runs[-1][0] == shift:
                    runs[-1][2] += n
                else:
                    runs.append([a, a + shift, n])
            a += 4
    return usa, eu, du, de, entry_u, entry_e, segs_u, segs_e, text, keep, runs, words, at


def apply(de, segs_e, segs_u, runs, words, at):
    out = {}
    for a, b, n in runs:
        src = at(de, segs_e, b)
        out.update((a + i, de[src + i]) for i in range(n))
    for a, w in words:
        out.update((a + i, w >> 8 * i & 255) for i in range(4))
    return out


def main():
    usa, eu, du, de, entry_u, entry_e, segs_u, segs_e, text, keep, runs, words, at = build()
    got = apply(de, segs_e, segs_u, runs, words, at)
    wrong = kept = total = 0
    for v, fs, ms, off, _ in segs_u:
        for a in range(v, v + fs):
            if text.addr <= a < text.end:
                continue
            total += 1
            if got.get(a, 0) != du[off + a - v]:
                kept, wrong = (kept + 1, wrong) if a & ~3 in keep else (kept, wrong + 1)
    lo, hi = min(s.addr for s in usa.sections if s.loaded), max(s.end for s in usa.sections if s.loaded)
    inside = sum(lo <= w < hi for _, w in words)
    print(f'{total} bytes of data, {len(runs)} runs, {len(words)} words ({inside} addresses, {len(words) - inside} values), '
          f'{wrong} wrong, {kept} kept as the disc has them')
    for a, w in words:
        if not lo <= w < hi:
            print(f'  {a:#x} {w:#010x} {usa.symbols_at(a)[:1] if hasattr(usa, "symbols_at") else ""}')
    if wrong or len(segs_u) != 1 or len(segs_e) != 1:
        return 1
    if '--check' in sys.argv:
        return 0
    out = next((a for a in sys.argv[1:] if not a.startswith('-')), OUT)
    with open(out, 'w', newline='\n') as f:
        f.write('// Generated by tools/disc_table.py: the Europe executable\'s data in the USA one\'s places. Addresses only, and the few\n')
        f.write('// values that differ.\n')
        f.write(f'inline constexpr uint32_t kUsaEntry = {entry_u:#x}u, kEuropeEntry = {entry_e:#x}u;\n')
        f.write(f'inline constexpr uint32_t kEuropeFileSize = {segs_e[0][1]:#x}u; // of its one segment\n')
        f.write('struct Segment { uint32_t address, fileSize, memorySize, flags; };\ninline constexpr Segment kUsaSegments[] = {')
        f.write(', '.join(f'{{{v:#x}u, {fs:#x}u, {ms:#x}u, {fl}u}}' for v, fs, ms, off, fl in segs_u) + '};\n')
        f.write('struct Run { uint32_t to, from, size; };\ninline constexpr Run kRuns[] = {\n')
        for i in range(0, len(runs), 4):
            f.write('    ' + ' '.join(f'{{{a:#x}, {b:#x}, {n:#x}}},' for a, b, n in runs[i:i + 4]) + '\n')
        f.write('};\nstruct Word { uint32_t at, value; };\ninline constexpr Word kWords[] = {\n')
        for i in range(0, len(words), 6):
            f.write('    ' + ' '.join(f'{{{a:#x}, {w:#x}}},' for a, w in words[i:i + 6]) + '\n')
        f.write('};\n')
    return 0


if __name__ == '__main__':
    sys.exit(main())
