#!/usr/bin/env python3
"""A crash report's offsets (platform/crash_report.cpp, NOTES.md "Crash reports") back into functions:
  python tools/crash_lookup.py <crash-*.txt> <the unstripped program>
The program is the one the report names ("stamp", "size"): tools/release/build.ps1 keeps it for each package in
dist/symbols-<version>/. Needs binutils' nm and addr2line (MSYS2's, on PATH or in C:/msys64/mingw64/bin)."""
import bisect, os, re, shutil, struct, subprocess, sys


def tool(name):
    return shutil.which(name) or os.path.join("C:/msys64/mingw64/bin", name + ".exe")


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    report, program = sys.argv[1:]
    with open(program, "rb") as f:
        head = f.read(4096)
    pe = struct.unpack_from("<I", head, 0x3C)[0]
    stamp = struct.unpack_from("<I", head, pe + 8)[0]
    base = struct.unpack_from("<Q", head, pe + 24 + 24)[0]
    text = open(report, encoding="utf-8", errors="replace").read()
    named = re.search(r"^Program: stamp (0x[0-9a-f]+)", text, re.M)
    if named and int(named.group(1), 16) != stamp:
        print(f"WARNING: the report is of another build (stamp {named.group(1)}, this program's is {stamp:#010x})")
    names = []
    for line in subprocess.run([tool("nm"), "-C", "--defined-only", program], capture_output=True, text=True, errors="replace").stdout.splitlines():
        parts = line.split(" ", 2)
        if len(parts) == 3 and parts[1] in "tTwWiu":
            names.append((int(parts[0], 16), parts[2]))
    names.sort()
    starts = [n[0] for n in names]

    def look(match):
        address = base + int(match.group(2), 16)
        at = bisect.bisect_right(starts, address) - 1
        if at < 0:
            return match.group(0)
        where = subprocess.run([tool("addr2line"), "-e", program, hex(address)], capture_output=True, text=True).stdout.strip()
        line = "" if where.startswith("??") else "  " + re.split(r"[\\/]", where)[-1]
        return f"{match.group(0)}  {names[at][1]} + {address - names[at][0]:#x}{line}"

    for line in text.split("The log's last lines:")[0].splitlines():
        print(re.sub(r"(rc_revenge_pro\w*\.exe)\+(0x[0-9a-f]+)", look, line))


main()
