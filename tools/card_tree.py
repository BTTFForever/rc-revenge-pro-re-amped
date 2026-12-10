#!/usr/bin/env python3
"""Lists a memory card folder (or a folder holding mc0 and mc1) as path, size and SHA-256, mtimes ignored, so two
cards can be compared byte for byte (PADS_CARD_DESIGN.md 5.2).

    card_tree.py <folder> [-o tree.txt]     the listing (one line per file or directory, sorted)
    card_tree.py --diff A B                 compares two folders or two saved listings; exit status 0 when identical

Lines: "<path> <size> <sha256>" for a file, "<path>/ dir" for a directory; paths relative to the folder, with "/".
Junctions and links are followed (tools/play.ps1 links the sandbox's mc0/mc1 to the kept cards).
"""
import argparse
import hashlib
import os
import sys


def tree(root):
    lines = []
    for folder, dirs, files in os.walk(root, followlinks=True):
        dirs.sort(key=str.lower)
        rel = os.path.relpath(folder, root).replace(os.sep, '/')
        if rel != '.':
            lines.append(f'{rel}/ dir')
        for name in sorted(files, key=str.lower):
            path = os.path.join(folder, name)
            with open(path, 'rb') as f:
                data = f.read()
            relpath = name if rel == '.' else f'{rel}/{name}'
            lines.append(f'{relpath} {len(data)} {hashlib.sha256(data).hexdigest()}')
    return lines


def load(path):
    if os.path.isdir(path):
        return tree(path)
    with open(path, encoding='utf-8') as f:
        return [line.rstrip('\n') for line in f if line.strip() and not line.startswith('#')]


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('paths', nargs='+')
    parser.add_argument('--diff', action='store_true')
    parser.add_argument('-o', '--output')
    args = parser.parse_args()
    if args.diff:
        if len(args.paths) != 2:
            parser.print_usage()
            return 2
        a, b = load(args.paths[0]), load(args.paths[1])
        only_a = [line for line in a if line not in set(b)]
        only_b = [line for line in b if line not in set(a)]
        for line in only_a:
            print(f'- {line}')
        for line in only_b:
            print(f'+ {line}')
        print(f'{len(a)} vs {len(b)} entries: {"identical" if not only_a and not only_b else "different"}')
        return 0 if not only_a and not only_b else 1
    if len(args.paths) != 1:
        parser.print_usage()
        return 2
    lines = tree(args.paths[0])
    text = '\n'.join(lines) + ('\n' if lines else '')
    if args.output:
        with open(args.output, 'w', encoding='utf-8', newline='\n') as f:
            f.write(text)
    else:
        sys.stdout.write(text)
    return 0


if __name__ == '__main__':
    sys.exit(main())
