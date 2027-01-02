#!/usr/bin/env python3
"""The reference corpus: runs the game on recorded input and checks it against what an earlier build did.

    corpus.py list                          the entries, their set and length
    corpus.py run [quick|full|NAME ...]     runs them and prints pass or fail for each, with the first difference
    corpus.py record [quick|full|NAME ...]  makes the expected results (twice: they must repeat) and the data
    corpus.py compare A.log B.log           compares two check logs

Options: --version usa|eu|both (default both), --build FOLDER (a build folder or an .exe; default build-decomp),
--only game,picture,movie,sound,card (what to compare; leave movie out for a release build: another FFmpeg), --set NAME=VALUE (an extra environment variable, to try a difference),
--like usa (run --version's disc with the other one's input against its expected results: one program for both discs, ONE_VERSION_DESIGN.md),
--data FOLDER (the local data; default $RC_CORPUS or ../corpus beside the repository), --jobs N (runs at once),
--keep (keep every run's folder, not only the failed ones').

The runs use PS2X_TEST_CLOCK: the game's time is its own vertical blanks, so a run is the same every time and goes as fast
as the computer can (NOTES.md "The reference corpus", docs/TESTING.md).

In the repository: this script, entries.json, plans/ (the input) and expected/ (hashes and race results only). The data
folder holds what contains the game's content (frame records, sound, cards, full logs) and must never be committed.
Standard library only.
"""
import argparse
import gzip
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
import threading
import time
from concurrent.futures import ThreadPoolExecutor

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
VERSIONS = {'usa': ('SLUS_201.53', 'RC Revenge Pro (USA).iso', 'build-decomp'),
            'eu': ('SLES_500.77', 'RC Revenge Pro (Europe).iso', 'build-decomp')}
KINDS = {'game': 'RPFS', 'picture': 'LN', 'movie': 'M', 'sound': 'A', 'card': 'C'}
BLOCK = 60  # race ticks between two expected hashes, and display cycles in one picture hash
BUTTONS = {'start': 0x0008, 'select': 0x0001, 'up': 0x0010, 'right': 0x0020, 'down': 0x0040, 'left': 0x0080,
           'l2': 0x0100, 'r2': 0x0200, 'l1': 0x0400, 'r1': 0x0800, 'triangle': 0x1000, 'circle': 0x2000,
           'cross': 0x4000, 'square': 0x8000}


# ---- input plans

def compile_plan(path):
    """A plan's lines to a version 2 .pad (the recorder's format, applied with PS2X_PAD_REPLAY_EXACT).

    epoch N            the lines after it count from the N-th finished level load (0: from the start)
    BUTTONS HOLD GAP   presses them for HOLD ms, then nothing for GAP ms (names joined by +, hex, or 0)
                       with p2 in front: player 2, at the same time as player 1's own lines
    drive MS K=V ...   holds a state: buttons=..., lx ly rx ry (0-255, 128 centre), gas brake (0-255)
    repeat N ... end   repeats the lines between
    # comment, shot NAME (ignored: lets plans written for PS2X_PAD_LIVE be used)
    """
    with open(path, encoding='utf-8') as f:
        source = [l.split('#')[0].strip() for l in f]

    def expand(lines):
        out, i = [], 0
        while i < len(lines):
            if lines[i].startswith('repeat '):
                depth, j = 1, i + 1
                while depth:
                    depth += lines[j].startswith('repeat ') - (lines[j] == 'end')
                    j += 1
                out += expand(lines[i + 1:j - 1]) * int(lines[i].split()[1])
                i = j
            else:
                out.append(lines[i])
                i += 1
        return out

    def mask(text):
        if text == '0':
            return 0
        if text.startswith('0x'):
            return int(text, 16)
        return sum(BUTTONS[b] for b in text.split('+'))

    def line(epoch, at, port, buttons=0, lx=128, ly=128, rx=128, ry=128, gas=0, brake=0):
        return (epoch, at, port, f'{epoch} {at} {buttons:04x} {lx:02x} {ly:02x} {rx:02x} {ry:02x} {port} {gas:02x} {brake:02x}')

    epoch, now = 0, [1, 1]
    out = [line(0, 0, 0), line(0, 0, 1)]  # both ports replayed: the computer's own pads and keys never reach a run
    frames = lambda ms: max(1, round(int(ms) * 60 / 1000))
    for text in expand(source):
        words = text.split()
        if not words or words[0] == 'shot':
            continue
        if words[0] == 'epoch':
            epoch, now = int(words[1]), [1, 1]
            out += [line(epoch, 0, 0), line(epoch, 0, 1)]
            continue
        port = 0
        if words[0] in ('p1', 'p2'):
            port = int(words[0][1]) - 1
            words = words[1:]
        if words[0] == 'drive':
            state = {}
            for pair in words[2:]:
                k, v = pair.split('=')
                state[k] = mask(v) if k == 'buttons' else int(v)
            out.append(line(epoch, now[port], port, **state))
            now[port] += frames(words[1])
            out.append(line(epoch, now[port], port))
        else:
            hold, gap = int(words[1]), int(words[2]) if len(words) > 2 else 400
            if mask(words[0]):
                out.append(line(epoch, now[port], port, mask(words[0])))
                out.append(line(epoch, now[port] + frames(hold), port))
            now[port] += frames(hold) + frames(gap)
    # in the game's order; a later line of the same frame and port replaces the one before
    last = {}
    for e, at, p, text in out:
        last[(e, at, p)] = text
    return '\n'.join(last[k] for k in sorted(last)) + '\n'


# ---- one run

def disc_image(version):
    elf, iso, _ = VERSIONS[version]
    game = os.path.join(ROOT, 'game', version)
    local = os.path.join(game, iso)
    if os.path.exists(local):
        return local
    with open(os.path.join(game, 'disc-image.txt'), encoding='utf-8-sig') as f:
        return f.readline().strip()


def executable(build, version):
    path = build or VERSIONS[version][2]
    path = path.replace('{version}', version)
    if not os.path.isabs(path):
        path = os.path.join(ROOT, path)
    if not path.lower().endswith('.exe'):
        path = os.path.join(path, 'rc_revenge_pro.exe')
    if not os.path.exists(path):
        sys.exit(f'no game at {path}')
    return path


def card_lines(folder):
    sys.path.insert(0, os.path.dirname(HERE))
    from card_tree import tree
    return [f'C {l}' for card in ('mc0', 'mc1') for l in
            [f'{card}/{x}' for x in tree(os.path.join(folder, card))] if '.rctmp' not in l]


def end_game(game):
    """Ends a game that did not end by itself: asks its window to close, as the close button does, and waits a minute. It
    never kills it: a game killed in the middle of a picture was twice left half ended in the graphics driver, and a hung
    one can be looked at. Returns a problem to report, or ''."""
    subprocess.run(['taskkill', '/PID', str(game.pid)], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    try:
        game.wait(60)
        return ''
    except subprocess.TimeoutExpired:
        return f'hung: process {game.pid} ignored a normal close for a minute and is still running (not killed)'


def run_game(entry, version, exe, data, folder, extra, dump=False, like=None):
    """Runs an entry in its own folder; returns (check lines by kind, problem or '', seconds)."""
    elf = VERSIONS[version][0]
    if os.path.exists(folder):
        shutil.rmtree(folder)
    disc = os.path.join(folder, 'disc')
    os.makedirs(disc)
    shutil.copy(os.path.join(ROOT, 'game', version, 'disc', elf), disc)
    card = entry.get('card')  # the card another entry left behind
    for slot in ('mc0', 'mc1'):
        if card:
            source = os.path.join(data, version, card, 'card', slot)
            if not os.path.isdir(source):
                return None, f'no starting card {source}: record {card} first', 0.0
            shutil.copytree(source, os.path.join(disc, slot))
        else:
            os.makedirs(os.path.join(disc, slot))
    settings = os.path.join(folder, 'appdata', 'rc-revenge-pro')
    os.makedirs(settings)
    os.makedirs(os.path.join(folder, 'localappdata'))
    with open(os.path.join(settings, 'settings.ini'), 'w', newline='\n') as f:
        f.write(''.join(f'{k}={v}\n' for k, v in {**DEFAULT_SETTINGS, **entry.get('settings', {})}.items()))
    pad = os.path.join(folder, 'input.pad')
    plan = entry.get('plan', 'none')
    like = like or version  # whose input and end
    plan = plan.get(like) if isinstance(plan, dict) else plan
    with open(pad, 'w', newline='\n') as f:
        f.write(compile_plan(os.path.join(HERE, 'plans', plan + '.plan')))
    end = entry['end'][like] if isinstance(entry['end'], dict) else entry['end']
    env = {k: v for k, v in os.environ.items() if not re.match(r'(PS2X|RC|ICO|SDL|VK)_', k)}
    msys = os.environ.get('RC_MSYS2', r'C:\msys64')
    env['PATH'] = os.path.join(msys, 'mingw64', 'bin') + os.pathsep + env.get('PATH', '')
    env.update({
        'APPDATA': os.path.join(folder, 'appdata'), 'LOCALAPPDATA': os.path.join(folder, 'localappdata'),
        'RC_DISC_IMAGE': disc_image(version), 'PS2X_PAD_REPLAY': pad, 'PS2X_PAD_REPLAY_EXACT': '1',
        'PS2X_TEST_CLOCK': '1', 'RC_CHECK_LOG': os.path.join(folder, 'check.log'),
        'RC_TEST_END': '0:20000' if end == 'quit' else end,
        'RC_SKIP_INTRO': '1', 'PS2X_DEBUG_PANEL': '0', 'PS2X_GS_GPU': '1', 'PS2X_GS_HW': '1', 'PS2X_GS_THREAD': '1',
        # the recorded draw lists hold the CPU's triangles; the default (the GPU's): --set RC_DRAW3D=gpu and --only without picture
        'RC_DRAW3D': 'records',
        'PS2X_MTVU': '1', 'PS2X_VU1_TIMING': '0', 'PS2X_GS_SHADER_PRELOAD': '0', 'RC_TRACK_SHADER': '1', 'RC_VU1_REF': '0',
        'PS2X_FULLSCREEN': '0', 'PS2X_WINDOW_SIZE': '640x480', 'PS2X_VSYNC': 'off', 'PS2X_VRR': '0', 'PS2X_AUDIO_MUTE': '1',
        # no controller is opened, so none is asked to do anything and the prompts never depend on one
        'PS2X_PAD1_DEVICE': 'keyboard', 'PS2X_PAD2_DEVICE': 'none', 'SDL_JOYSTICK_HIDAPI': '0', 'SDL_JOYSTICK_RAWINPUT': '0',
        'SDL_XINPUT_ENABLED': '0', 'SDL_JOYSTICK_DIRECTINPUT': '0', 'SDL_JOYSTICK_WGI': '0',
    })
    for k, v in entry.get('env', {}).items():  # null: not set at all
        env.pop(k, None) if v is None else env.update({k: v})
    if dump:
        env.update({'RC_FRAME_RECORD': os.path.join(folder, 'clip.rcfr'), 'RC_FRAME_RECORD_REF': 'off',
                    'RC_FRAME_RECORD_DRAWLISTS': '1', 'RC_DRAW2D': 'records', 'RC_FRAME_RECORD_TAGS': '0', 'RC_FRAME_RECORD_AT': entry.get('clip', 'cycle:1200+45'),
                    'PS2X_AUDIO_DUMP': os.path.join(folder, 'sound.wav'), 'RC_AUDIO_TRACE': os.path.join(folder, 'sound.rcat')})
    env.update(extra)
    began = time.time()
    info = subprocess.STARTUPINFO()
    info.dwFlags |= subprocess.STARTF_USESHOWWINDOW
    info.wShowWindow = 4  # shown without being made the active window
    with open(os.path.join(folder, 'session.log'), 'wb') as log:
        game = subprocess.Popen([exe, os.path.join(disc, elf)], cwd=folder, env=env, stdin=subprocess.DEVNULL, stdout=log,
                                stderr=subprocess.STDOUT, startupinfo=info, creationflags=0x08000000)
        problem = ''
        try:
            code = game.wait(entry.get('timeout', 1800))
            if code:
                problem = f'the game ended with exit code {code:#x}'
        except subprocess.TimeoutExpired:
            problem = end_game(game)
            problem = problem or f'did not reach its end ({end}) in {entry.get("timeout", 1800)} s'
        except BaseException:  # Ctrl+C: no game is left running
            end_game(game)
            raise
    seconds = time.time() - began
    with open(os.path.join(folder, 'session.log'), encoding='utf-8', errors='replace') as f:
        text = f.read()
    if '[test-clock]' not in text:
        problem = problem or 'this build has no PS2X_TEST_CLOCK'
    elif (settings + os.sep).replace('/', '\\').lower() not in text.replace('/', '\\').lower():
        problem = problem or 'the [settings] line names another folder'
    checks = read_log(os.path.join(folder, 'check.log'))
    if not problem and end == 'quit' and checks['E'] != ['E quit from the menu']:
        problem = 'did not quit from the menu'
    if not problem and not checks['E']:
        problem = f'ended before {end}'
    checks['C'] = card_lines(disc)
    return checks, problem, seconds


# The same for every entry, whatever the player's own defaults become. The prompts are the PS2's, so no controller matters.
DEFAULT_SETTINGS = {'language': 'english', 'race_fps': 60, 'smooth_motion': 1, 'aspect': '16:9', 'hud': 'corrected', 'fullscreen': 0, 'vsync': 'off', 'vrr': 0,
                    'button_prompts': 'ps2', 'split': 'horizontal', 'hud_scale': 100, 'menu_scale': 100}


# ---- results

def read_log(path):
    """The check log's lines by kind. What the game's thread wrote after the end line is dropped; the picture lines come
    from the reader's thread, a few cycles behind, and are kept."""
    out = {k: [] for k in 'RPFSLNACE'}
    ended = False
    if os.path.exists(path):
        opener = gzip.open if path.endswith('.gz') else open
        with opener(path, 'rt', encoding='ascii', errors='replace') as f:
            for text in f:
                text = text.rstrip('\n')
                kind = text[:1]
                if kind in out and (not ended or kind in 'LN'):
                    out[kind].append(text)
                    ended = ended or kind == 'E'
    return out


def short(checks):
    """The form kept in the repository."""
    out = []
    ticks = checks['R']
    out += [t for i, t in enumerate(ticks) if i % BLOCK == 0 or i == len(ticks) - 1]
    out += [t for i, t in enumerate(checks['P']) if i % BLOCK == 0]
    out += checks['F'] + checks['S'] + checks['A'] + checks['C'] + checks['E']
    # A movie's pictures apart (M): they depend on the FFmpeg that decoded them, which differs between the development
    # builds (MSYS2's) and the release builds (the project's own static one).
    lists = [(l.split()[-1], is_movie(l)) for l in checks['L']]
    for i in range(0, len(lists) - BLOCK + 1, BLOCK):
        block = lists[i:i + BLOCK]
        digest = lambda parts: hashlib.sha256(' '.join(parts).encode()).hexdigest()[:16]
        out.append(f'L {i} {digest("movie" if movie else h for h, movie in block)}')
        if any(movie for _, movie in block):
            out.append(f'M {i} {digest(h for h, movie in block if movie)}')
    fine = [l.split()[-1] for l in checks['N']]  # the native 2D draws' positions past the lists' 1/16 pixel
    for i in range(0, len(fine) - BLOCK + 1, BLOCK):
        out.append(f'N {i} {hashlib.sha256(" ".join(fine[i:i + BLOCK]).encode()).hexdigest()[:16]}')
    return out


def is_movie(line):
    """A display cycle of nothing but whole uploaded pictures (640x240 at least): a movie, or its still."""
    _, _, kicks, commands, payload, _ = line.split()
    return int(kicks) == 0 and 0 < int(commands) <= 3 and int(payload) >= 614400


def compare(expected, checks, only, full=None):
    """The differences, one text per kind that differs. expected: short lines. full: the recorded run's whole log, for the
    exact tick or cycle."""
    want = {k: [l for l in expected if l[:1] == k] for k in 'RPFSLNMAC'}
    have = {k: [l for l in short(checks) if l[:1] == k] for k in 'RPFSLNMAC'}
    out = []
    for group in only:
        for kind in KINDS[group]:
            a, b = want[kind], have[kind]
            if kind == 'P' and not a:  # recorded before the cars' own line
                continue
            if kind in 'LNM' and abs(len(a) - len(b)) <= 3:  # the window closes a little after the end line
                a, b = a[:min(len(a), len(b))], b[:min(len(a), len(b))]
            if a == b:
                continue
            at = next((i for i in range(min(len(a), len(b))) if a[i] != b[i]), min(len(a), len(b)))
            what = {'R': 'race state', 'P': 'cars', 'F': 'race result', 'S': 'scenes', 'L': 'picture lists', 'N': 'native 2D positions', 'M': 'movie pictures', 'A': 'sound', 'C': 'memory card'}[kind]
            text = f'{what}: '
            if at >= len(a):
                text += f'goes on past the recording ({len(b)} against {len(a)} checks), first "{b[at]}"'
            elif at >= len(b):
                text += f'stops early ({len(b)} of {len(a)} checks), next was "{a[at]}"'
            else:
                text += f'check {at + 1} of {len(a)} differs: "{b[at]}", recorded "{a[at]}"'
            if full and kind in 'RPLN' and full[kind] and at < len(a):
                x, y = full[kind], checks[kind]
                same = lambda p, q: p.split()[-1] == q.split()[-1] or (kind == 'L' and is_movie(p) and is_movie(q))
                i = next((i for i in range(min(len(x), len(y))) if not same(x[i], y[i])), min(len(x), len(y)))
                if kind == 'R' and i < min(len(x), len(y)):
                    text += f'; exactly at race tick {x[i].split()[1]} ({int(x[i].split()[2]) / 1000:.2f} s)'
                elif kind == 'P' and i < min(len(x), len(y)):
                    text += f'; exactly at race tick {x[i].split()[1]}'
                elif i < min(len(x), len(y)):
                    text += f'; exactly at display cycle {x[i].split()[1]}'
            out.append(text)
    return out


def expected_path(version, name):
    return os.path.join(HERE, 'expected', version, name + '.txt')


def load_entries():
    with open(os.path.join(HERE, 'entries.json'), encoding='utf-8') as f:
        return json.load(f)


def choose(entries, names, versions):
    out = []
    for version in versions:
        for e in entries:
            if version not in e.get('versions', ['usa', 'eu']):
                continue
            quick = e.get('quick', False)
            quick = version in quick if isinstance(quick, list) else quick
            if 'full' in names or e['name'] in names or ('quick' in names and quick):
                out.append((e, version))
    known = {e['name'] for e in entries} | {'quick', 'full'}
    for n in names:
        if n not in known:
            sys.exit(f'no entry {n}')
    return out


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('command', choices=['list', 'run', 'record', 'compare'])
    parser.add_argument('names', nargs='*')
    parser.add_argument('--version', default='both', choices=['usa', 'eu', 'both'])
    parser.add_argument('--like', choices=['usa', 'eu'])
    parser.add_argument('--build')
    parser.add_argument('--only', default=','.join(KINDS))
    parser.add_argument('--set', action='append', default=[])
    parser.add_argument('--data', default=os.environ.get('RC_CORPUS') or os.path.join(os.path.dirname(ROOT), 'corpus'))
    parser.add_argument('--jobs', type=int, default=1)
    parser.add_argument('--keep', action='store_true')
    args = parser.parse_args()
    only = args.only.split(',')
    if args.command == 'compare':
        a, b = read_log(args.names[0]), read_log(args.names[1])
        differences = compare(short(a), b, [k for k in only if k != 'card'], a)
        print('\n'.join(differences) or 'the same')
        return 1 if differences else 0
    entries = load_entries()
    versions = ['usa', 'eu'] if args.version == 'both' else [args.version]
    if args.command == 'list':
        for e, version in choose(entries, args.names or ['full'], versions):
            quick = e.get('quick', False)
            print(f'{version:4}{"quick" if quick is True or quick and version in quick else "full":6}{e["name"]:22}{e.get("about", "")}')
        return 0
    chosen = choose(entries, args.names or ['quick'], versions)
    data = os.path.abspath(args.data)
    if os.path.normcase(data).startswith(os.path.normcase(os.path.join(ROOT, ''))):
        sys.exit('the data folder must be outside the repository: it holds the game\'s content')
    extra = dict(s.split('=', 1) for s in args.set)
    label = 'record' if args.command == 'record' else 'run'
    lock = threading.Lock()
    done = {}  # (version, name) -> its folder is recorded: entries that start from another's card wait for it
    ready = threading.Condition(lock)
    waiting = {(v, e['name']) for e, v in chosen}

    def one(item):
        entry, version = item
        name = entry['name']
        exe = executable(args.build, version)
        folder = os.path.join(data, 'runs', label, version, name)
        kept = os.path.join(data, version, name)
        try:
            if args.command == 'record' and entry.get('card') and (version, entry['card']) in waiting:
                with ready:
                    ready.wait_for(lambda: (version, entry['card']) in done)
            checks, problem, seconds = run_game(entry, version, exe, data, folder, extra, like=args.like)
            if args.command == 'record':
                if not problem:
                    again, problem, more = run_game(entry, version, exe, data, folder + '-2', extra, dump=True)  # (the clip: the same pictures)
                    seconds += more
                    if not problem:
                        problem = '; '.join(compare(short(checks), again, list(KINDS), checks))
                        problem = problem and 'the second run differs: ' + problem
                if not problem:
                    keep_data(folder, folder + '-2', kept, checks)
                    path = expected_path(version, name)
                    os.makedirs(os.path.dirname(path), exist_ok=True)
                    with open(path, 'w', newline='\n') as f:
                        f.write('\n'.join(short(checks)) + '\n')
            elif not problem:
                path = expected_path(args.like or version, name)
                if not os.path.exists(path):
                    problem = 'nothing recorded to compare with'
                else:
                    with open(path, encoding='ascii') as f:
                        expected = f.read().splitlines()
                    if args.like and args.like != version:  # the sound's requests hold the disc's own file places; the samples count
                        requests = lambda lines: [' '.join(l.split()[:-1]) if l[:1] == 'A' else l for l in lines]
                        expected, checks = requests(expected), {**checks, 'A': requests(checks['A'])}
                    log = os.path.join(kept, 'check.log.gz')
                    problem = '; '.join(compare(expected, checks, only, read_log(log) if os.path.exists(log) else None))
        except Exception as error:  # one entry's trouble never stops the others
            checks, problem, seconds = None, f'{type(error).__name__}: {error}', 0.0
        with ready:
            ticks = len(checks['R']) if checks else 0
            print(f'{"FAIL" if problem else "pass"}  {version:4}{name:22}{seconds:6.0f} s  {ticks:6} race ticks, '
                  f'{len(checks["L"]) if checks else 0:6} pictures, {len(checks["A"]) if checks else 0:4} s of sound', flush=True)
            if problem:
                print(f'      {problem}\n      {folder}', flush=True)
            done[(version, name)] = not problem
            ready.notify_all()
        if not problem and not args.keep:
            shutil.rmtree(folder, ignore_errors=True)
            shutil.rmtree(folder + '-2', ignore_errors=True)
        return not problem

    began = time.time()
    with ThreadPoolExecutor(args.jobs) as pool:
        results = list(pool.map(one, chosen))
    print(f'{sum(results)} of {len(results)} passed in {time.time() - began:.0f} s')
    return 0 if all(results) else 1


def keep_data(first, second, kept, checks):
    if os.path.exists(kept):
        shutil.rmtree(kept)
    os.makedirs(kept)
    with open(os.path.join(first, 'check.log'), 'rb') as a, gzip.open(os.path.join(kept, 'check.log.gz'), 'wb') as b:
        shutil.copyfileobj(a, b)
    shutil.copy(os.path.join(first, 'input.pad'), kept)
    shutil.copy(os.path.join(first, 'session.log'), kept)
    for name in ('clip.rcfr', 'sound.wav', 'sound.rcat'):
        if os.path.exists(os.path.join(second, name)):
            shutil.move(os.path.join(second, name), kept)
    for slot in ('mc0', 'mc1'):
        shutil.copytree(os.path.join(first, 'disc', slot), os.path.join(kept, 'card', slot))


if __name__ == '__main__':
    sys.exit(main())
