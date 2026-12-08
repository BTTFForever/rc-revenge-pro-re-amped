#!/usr/bin/env python3
"""Compares two sound dumps of the same scenario (AUDIO_DESIGN.md 4.1 "whole game, live", batch 6).

  tools/audio_compare.py EMU.wav NATIVE.wav [--floor X.wav Y.wav]... [-v] [--from S] [--len S]

A and B are PS2X_AUDIO_DUMP files (S16 PCM; a zero WAV header, as a run ended with `quit` leaves, is fine: the PCM
starts at byte 44 and is taken as 48 kHz stereo). A is the reference (the emulated path), B the one under test.

What it does:
  1. Global lag: the 10 ms loudness envelopes are cross-correlated (B against A, +-`--max-lag` s).
  2. Per 1 s window of A, B's lag is searched again around the global one (+-`--drift` ms, on 1 ms envelopes, so the two
     runs may drift), then refined to the sample on the waveform (+-15 ms). "wave" is the waveform correlation there:
     near 1 where both runs play the same samples (music, the intro), low where they only play the same kind of sound
     (two races are never the same race). Windows at `--same` (0.9) or more are "windows with the same samples": the
     limits of 4.1 can be asked of those whatever the rest of the run does.
  3. Per window: RMS of both (dBFS over both channels) and the difference; the same per octave band (a half-band filter
     pyramid: 16k, 8k, 4k, 2k, 1k, 500, 250, 125, 63 Hz and what is below), and for the side signal L - R (the
     stereo picture: Dolby Surround's rear sounds are there). A band counts in a window when it holds at least -40 dB
     of the window's energy in either file.
  4. Clicks, per file over the compared stretch: "steps" are sample steps over `--step` (12000) on either channel;
     "isolated" are steps over `--click` (4000) that are also over 8 times the RMS step of the 5 ms around them (a jump
     the sound around it does not explain). Steps within 2 ms count once.
  5. Silence: a window under `--silence` dBFS (-70) in both files is skipped; under it in one file only it is an "edge"
     window (a sound that starts or ends at a different time, by more than 20 ms) and counts against the RMS check.
  6. The table against 4.1's limits: every window's RMS within 0.5 dB, every counted band within 1 dB, no extra
     clicks in B. That is the strict verdict.
  7. `--floor X Y` (repeatable): two runs of the SAME path (emu against emu). The same numbers for that pair are the
     run-to-run floor. Live runs are not the same race twice, so where the strict verdict fails the tool also says
     whether B is inside the floor: median within +0.25 dB and 90th percentile within +0.5 dB of the worst floor
     pair's (RMS and bands), mean signed difference ("bias": what is left when the random part averages out) within
     the floor's +-0.25 dB (a band's: within the floor's largest band bias +-0.5 dB), extra clicks not above the
     floor's spread. One floor pair is a thin floor; three runs a path (three pairs) are better.

Self-test: a dump against itself with 15,629 frames of silence put in front gives RMS 0.00 dB in every window and
bands within 0.08 dB (what the band measure leaves when the halvings fall on other samples).

Exit status: 0 strict pass or inside the floor, 1 otherwise. Needs Python 3.12 (math.sumprod); no other packages.
About 40 s for two 100 s dumps.
"""
import argparse
import array
import itertools
import math
import struct
import sys
from operator import sub

BANDS = ['16k', '8k', '4k', '2k', '1k', '500', '250', '125', '63', '<47']
NAMES = BANDS + ['L-R']  # the last row is not a band: the side signal, (L - R) / sqrt(2), at the full rate
SIDE = len(BANDS)


def halfband(half):
    """A half-band low-pass of 2 * half + 1 taps (windowed sinc, Blackman)."""
    h = []
    for k in range(-half, half + 1):
        if k == 0:
            c = 0.5
        elif k % 2 == 0:
            c = 0.0
        else:
            c = math.sin(math.pi * k / 2) / (math.pi * k)
        w = 0.42 + 0.5 * math.cos(math.pi * k / (half + 1)) + 0.08 * math.cos(2 * math.pi * k / (half + 1))
        h.append(c * w)
    s = sum(h)
    return [x / s for x in h]


def half_length(level):
    """Longer filters where the rate is low: the low bands hold few cycles a second, so what the halving folds back
    into them must be small or their energy would depend on where the samples fall."""
    return 15 if level < 2 else 31 if level < 4 else 63


OVERSAMPLED = 4  # the first band taken at twice its critical rate (1 kHz)


def rate_level(band):
    """How many times 48 kHz is halved for a band's running sums."""
    if band == SIDE:
        return 0
    if band == len(BANDS) - 1:
        return band - 1
    return band if band < OVERSAMPLED else band - 1


def db(power):
    return 10 * math.log10(power) if power > 1e-12 else -120.0


class Track:
    def __init__(self, path):
        self.path = path
        with open(path, 'rb') as f:
            raw = f.read()
        self.rate, self.channels, start, size = 48000, 2, 44, len(raw) - 44
        if raw[:4] == b'RIFF' and raw[8:12] == b'WAVE':
            pos = 12
            while pos + 8 <= len(raw):
                tag, n = raw[pos:pos + 4], struct.unpack('<I', raw[pos + 4:pos + 8])[0]
                if tag == b'fmt ':
                    fmt, ch, rate, _, _, bits = struct.unpack('<HHIIHH', raw[pos + 8:pos + 24])
                    if bits != 16:
                        sys.exit('%s: only 16-bit PCM' % path)
                    self.rate, self.channels = rate, ch
                if tag == b'data':
                    start = pos + 8
                    size = n if 0 < n <= len(raw) - start else len(raw) - start
                    break
                pos += 8 + n + (n & 1)
        size -= size % (2 * self.channels)
        d = array.array('h')
        d.frombytes(raw[start:start + size])
        if sys.byteorder == 'big':
            d.byteswap()
        if self.channels == 1:
            self.l = self.r = d
        else:
            self.l, self.r = d[0::self.channels], d[1::self.channels]
        self.n = len(self.l)
        self._env = self._bands = None

    def seconds(self):
        return self.n / self.rate

    def energy(self, a, b):
        """Sum of squares of both channels over frames [a, b)."""
        a, b = max(a, 0), min(b, self.n)
        if b <= a:
            return 0.0
        l, r = self.l[a:b], self.r[a:b]
        return float(math.sumprod(l, l) + math.sumprod(r, r))

    def env(self):
        """Amplitude per 1 ms (RMS of both channels)."""
        if self._env is None:
            step = self.rate // 1000
            self._env = [math.sqrt(self.energy(i, i + step) / (2 * step)) for i in range(0, self.n - step + 1, step)]
        return self._env

    def bands(self):
        """Running energy sums per band (both channels): bands()[band][i] is the energy of the band's first i samples
        at the band's rate, 48 kHz halved rate_level(band) times.

        The top bands are what a half-band low-pass leaves out, at the rate before the halving. From OVERSAMPLED on
        (1 kHz and below) a band is taken at twice that rate, as the low-pass output minus the next low-pass output
        brought back up: a band sampled at exactly twice its top frequency cannot tell a tone near that top from its
        phase, and in the low bands that zone (about 1 Hz wide in a 1 s window) is not small."""
        if self._bands is not None:
            return self._bands
        levels = len(BANDS) - 1
        sums = [None] * len(BANDS)

        def add(band, squares):
            if sums[band] is None:
                sums[band] = squares
            else:
                sums[band] = [p + q for p, q in zip(sums[band], squares)]

        for ch in ((self.l, self.r) if self.channels > 1 else (self.l,)):
            x = [float(v) for v in ch]
            before = None  # the low-pass output the current x is every second sample of
            for level in range(levels):
                half = half_length(level)
                h = halfband(half)
                xp = [0.0] * half + x + [0.0] * half
                lp = [math.sumprod(h, xp[i:i + 2 * half + 1]) for i in range(len(x))]
                if level < OVERSAMPLED:
                    add(level, [(p - q) * (p - q) for p, q in zip(x, lp)])
                else:
                    # lp at twice its rate: its own samples, and between them the half-band filter's odd taps
                    odd = [2.0 * h[half + k] for k in range(1, half + 1, 2)]
                    taps = odd[::-1] + odd
                    reach = len(odd)
                    lpp = [0.0] * (reach - 1) + lp + [0.0] * reach
                    between = [math.sumprod(taps, lpp[i:i + 2 * reach]) for i in range(len(lp))]
                    up = [v for pair in zip(lp, between) for v in pair]
                    add(level, [(p - q) * (p - q) for p, q in zip(before, up)])
                if level == levels - 1:
                    add(levels, [q * q for q in lp])
                before = lp
                x = lp[::2]
        if self.channels > 1:
            sums.append([0.5 * (p - q) * (p - q) for p, q in zip(self.l, self.r)])
        else:
            sums.append([0.0] * self.n)
        self._bands = []
        for band in sums:
            run = array.array('d', [0.0])
            run.extend(itertools.accumulate(band))
            self._bands.append(run)
        return self._bands

    def band_energy(self, band, a, b):
        """Energy of a band over frames [a, b), in full-rate terms."""
        level = rate_level(band)
        run = self.bands()[band]
        half = (1 << level) >> 1
        s = min(max((a + half) >> level, 0), len(run) - 1)
        e = min(max((b + half) >> level, 0), len(run) - 1)
        return (run[e] - run[s]) * (1 << level) if e > s else 0.0

    def clicks(self, a, b, step_thr, click_thr):
        """(steps, isolated) in frames [a, b): lists of (frame, size)."""
        a, b = max(a, 1), min(b, self.n)
        steps, isolated = [], []
        blk = 480
        for ch in ((self.l, self.r) if self.channels > 1 else (self.l,)):
            for s in range(a, b, blk):
                e = min(s + blk, b)
                d = list(map(sub, ch[s:e], ch[s - 1:e - 1]))
                top = max(max(d), -min(d))
                if top <= click_thr:
                    continue
                lo, hi = max(s - 240, 1), min(e + 240, self.n)
                dd = list(map(sub, ch[lo:hi], ch[lo - 1:hi - 1]))
                for i, v in enumerate(d):
                    v = abs(v)
                    if v > step_thr:
                        steps.append((s + i, v))
                    if v > click_thr:
                        c = s + i - lo
                        around = dd[max(c - 240, 0):max(c - 4, 0)] + dd[c + 5:c + 241]
                        if around and v > 8 * math.sqrt(math.sumprod(around, around) / len(around)):
                            isolated.append((s + i, v))
        return merge(steps, self.rate), merge(isolated, self.rate)


def merge(events, rate):
    out = []
    for f, v in sorted(events):
        if out and f - out[-1][0] <= rate // 500:
            if v > out[-1][1]:
                out[-1] = (out[-1][0], v)
        else:
            out.append((f, v))
    return out


def ncorr(x, y):
    n = len(x)
    if n < 2 or len(y) != n:
        return 0.0
    mx, my = sum(x) / n, sum(y) / n
    sxx = math.sumprod(x, x) - n * mx * mx
    syy = math.sumprod(y, y) - n * my * my
    if sxx <= 1e-9 or syy <= 1e-9:
        return 0.0
    return (math.sumprod(x, y) - n * mx * my) / math.sqrt(sxx * syy)


def global_lag(a, b, max_lag_s):
    """Lag in ms (B later than A by that) from the 10 ms log envelopes."""
    ea, eb = a.env(), b.env()
    la = [math.log10(1 + math.sqrt(math.sumprod(ea[i:i + 10], ea[i:i + 10]) / 10)) for i in range(0, len(ea) - 9, 10)]
    lb = [math.log10(1 + math.sqrt(math.sumprod(eb[i:i + 10], eb[i:i + 10]) / 10)) for i in range(0, len(eb) - 9, 10)]
    best = (-2.0, 0)
    for lag in range(-max_lag_s * 100, max_lag_s * 100 + 1):
        lo, hi = max(0, -lag), min(len(la), len(lb) - lag)
        if hi - lo < min(500, len(la) // 2, len(lb) // 2) or hi - lo < 50:
            continue
        c = ncorr(la[lo:hi], lb[lo + lag:hi + lag])
        if c > best[0]:
            best = (c, lag)
    return best[1] * 10, best[0]


def wave_corr(a, b, sa, sb, n):
    """Waveform correlation of A[sa:sa+n] and B[sb:sb+n], both channels."""
    if sa < 0 or sb < 0 or sa + n > a.n or sb + n > b.n:
        return 0.0
    al, ar, bl, br = a.l[sa:sa + n], a.r[sa:sa + n], b.l[sb:sb + n], b.r[sb:sb + n]
    ea = math.sumprod(al, al) + math.sumprod(ar, ar)
    eb = math.sumprod(bl, bl) + math.sumprod(br, br)
    if ea <= 0 or eb <= 0:
        return 0.0
    return (math.sumprod(al, bl) + math.sumprod(ar, br)) / math.sqrt(float(ea) * float(eb))


def best_shift(a, b, sa, sb, n, reach, stride):
    """The shift d in [-reach, reach] where B[sb+d:] fits A[sa:] best over n frames (every stride-th frame pair is
    summed, which estimates the whole sum)."""
    if sa < 0 or sb - reach < 0 or sa + n > a.n or sb + reach + n > b.n:
        return 0
    al, ar = a.l[sa:sa + n:stride].tolist(), a.r[sa:sa + n:stride].tolist()
    bl, br = b.l[sb - reach:sb + reach + n].tolist(), b.r[sb - reach:sb + reach + n].tolist()
    best = (None, 0)
    for d in range(-reach, reach + 1):
        o = d + reach
        c = math.sumprod(al, bl[o:o + n:stride]) + math.sumprod(ar, br[o:o + n:stride])
        if best[0] is None or c > best[0]:
            best = (c, d)
    return best[1]


class Window:
    pass


def compare(a, b, args, quiet=False):
    rate = a.rate
    if b.rate != rate:
        sys.exit('sample rates differ')
    ms = rate // 1000
    glag, gcorr = global_lag(a, b, args.max_lag)
    ea, eb = a.env(), b.env()
    a.bands(), b.bands()
    silence = 2 * rate * (32768.0 * 10 ** (args.silence / 20)) ** 2  # energy of a silent 1 s window (both channels)
    first = max(0, -glag) + args.drift
    start_s = max(args.start, math.ceil(first / 1000))
    end_ms = min(len(ea), len(eb) - glag) - args.drift
    end_s = end_ms // 1000
    if args.length:
        end_s = min(end_s, start_s + args.length)
    wins = []
    prev = glag
    for s in range(start_s, end_s):
        w = Window()
        w.s = s
        xa = ea[s * 1000:s * 1000 + 1000]
        w.ea = a.energy(s * rate, (s + 1) * rate)
        # the envelope lag: best correlation, leaning a little towards the last window's
        best = (-9.0, prev)
        if w.ea > silence:
            for lag in range(glag - args.drift, glag + args.drift + 1):
                p = s * 1000 + lag
                if p < 0 or p + 1000 > len(eb):
                    continue
                c = ncorr(xa, eb[p:p + 1000]) - 0.0002 * abs(lag - prev)
                if c > best[0]:
                    best = (c, lag)
        w.env_corr = best[0] if best[0] > -9 else 0.0
        lag = best[1] * ms
        # to the sample, on the waveform (the search on every 16th frame, then every 4th; the figure on all)
        wbest = (0.0, lag)
        if w.ea > silence:
            for base in (lag, prev * ms, glag * ms):  # the last two in case the envelope misled
                if wbest[0] >= 0.5 or (base != lag and abs(base - lag) <= 15 * ms):
                    continue
                d = best_shift(a, b, s * rate, s * rate + base, rate, 15 * ms, 16)
                d += best_shift(a, b, s * rate, s * rate + base + d, rate, 8, 4)
                c = wave_corr(a, b, s * rate, s * rate + base + d, rate)
                if c > wbest[0]:
                    wbest = (c, base + d)
        w.wave = wbest[0]
        if w.wave >= 0.5:
            lag = wbest[1]
        w.lag = lag
        prev = round(lag / ms)
        sb = s * rate + lag
        w.eb = b.energy(sb, sb + rate)
        w.silent = w.ea <= silence and w.eb <= silence
        w.edge = not w.silent and (w.ea <= silence or w.eb <= silence)
        if w.edge:
            # A sound that starts or stops at the window's rim: within +-20 ms of slack it is silence in both.
            for d in range(-20, 21, 5):
                if w.ea <= silence and b.energy(sb + d * ms, sb + d * ms + rate) <= silence:
                    w.silent, w.edge = True, False
                elif w.eb <= silence and a.energy(s * rate + d * ms, (s + 1) * rate + d * ms) <= silence:
                    w.silent, w.edge = True, False
        w.da, w.db = db(w.ea / (2 * rate * 32768.0 ** 2)), db(w.eb / (2 * rate * 32768.0 ** 2))
        w.diff = w.db - w.da
        w.bands = []
        ta = tb = 0.0
        pa, pb = [], []
        for k in range(len(NAMES)):
            x, y = a.band_energy(k, s * rate, (s + 1) * rate), b.band_energy(k, sb, sb + rate)
            pa.append(x)
            pb.append(y)
            if k != SIDE:
                ta += x
                tb += y
        for k in range(len(NAMES)):
            if w.silent or w.edge or (pa[k] < 1e-4 * ta and pb[k] < 1e-4 * tb) or pa[k] <= 0 or pb[k] <= 0:
                w.bands.append(None)
            else:
                w.bands.append(db(pb[k]) - db(pa[k]))
        wins.append(w)
    res = Result()
    res.a, res.b, res.glag, res.gcorr, res.wins = a, b, glag, gcorr, wins
    if wins:
        fa, fb = wins[0].s * rate, (wins[-1].s + 1) * rate
        res.clicks_a = a.clicks(fa, fb, args.step, args.click)
        res.clicks_b = b.clicks(fa + wins[0].lag, fb + wins[-1].lag, args.step, args.click)
    else:
        res.clicks_a = res.clicks_b = ([], [])
    res.finish(args)
    return res


def stats(values):
    """(count, median, 90th percentile, max, mean signed) of |values|."""
    if not values:
        return (0, 0.0, 0.0, 0.0, 0.0)
    v = sorted(abs(x) for x in values)
    return (len(v), v[len(v) // 2], v[min(len(v) - 1, int(len(v) * 0.9))], v[-1], sum(values) / len(values))


class Result:
    def finish(self, args):
        sounding = [w for w in self.wins if not w.silent]
        self.silent = len(self.wins) - len(sounding)
        self.edges = [w for w in sounding if w.edge]
        both = [w for w in sounding if not w.edge]
        self.rms = stats([w.diff for w in both])
        self.rms_within = sum(1 for w in both if abs(w.diff) <= args.rms_limit)
        self.same = [w for w in both if w.wave >= args.same]
        self.rms_same = stats([w.diff for w in self.same])
        self.rms_same_within = sum(1 for w in self.same if abs(w.diff) <= args.rms_limit)
        self.band = []
        for k in range(len(NAMES)):
            self.band.append(stats([w.bands[k] for w in both if w.bands[k] is not None]))
        worst = [max(abs(x) for x in w.bands if x is not None) for w in both if any(x is not None for x in w.bands)]
        self.band_worst = stats(worst)
        self.band_within = sum(1 for x in worst if x <= args.band_limit)
        allb = [x for w in both for x in w.bands if x is not None]
        self.band_all = stats(allb)
        self.band_all_within = sum(1 for x in allb if abs(x) <= args.band_limit)
        worst_same = [max(abs(x) for x in w.bands if x is not None) for w in self.same
                      if any(x is not None for x in w.bands)]
        self.band_same = stats(worst_same)
        self.band_same_within = sum(1 for x in worst_same if x <= args.band_limit)
        self.steps = (len(self.clicks_a[0]), len(self.clicks_b[0]))
        self.isolated = (len(self.clicks_a[1]), len(self.clicks_b[1]))
        self.strict_rms = not self.edges and self.rms[0] > 0 and self.rms[3] <= args.rms_limit
        self.strict_band = self.band_worst[0] == 0 or self.band_worst[3] <= args.band_limit
        self.strict_clicks = self.steps[1] <= self.steps[0] and self.isolated[1] <= self.isolated[0]
        self.strict = self.strict_rms and self.strict_band and self.strict_clicks

    def name(self):
        return '%s vs %s' % (self.a.path, self.b.path)

    def report(self, args, verbose):
        print('A %s: %.1f s' % (self.a.path, self.a.seconds()))
        print('B %s: %.1f s' % (self.b.path, self.b.seconds()))
        print('global lag: B later by %+d ms (10 ms envelope correlation %.4f); %d windows of 1 s compared, %d silent in '
              'both, %d edge' % (self.glag, self.gcorr, len(self.wins), self.silent, len(self.edges)))
        lags = [w.lag * 1000.0 / self.a.rate for w in self.wins if not w.silent and not w.edge]
        if lags:
            print('window lags %+.1f to %+.1f ms; windows with the same samples (waveform correlation >= %.2f): %d' % (
                min(lags), max(lags), args.same, len(self.same)))
        if verbose:
            print('   s    A dBFS  B dBFS   diff    lag ms   wave  worst band')
            for w in self.wins:
                if w.silent:
                    print('%4d   silent' % w.s)
                    continue
                bands = [(abs(x), NAMES[k], x) for k, x in enumerate(w.bands) if x is not None]
                wb = max(bands) if bands else None
                print('%4d  %7.2f %7.2f %+6.2f%s %+8.1f  %5.3f  %s' % (
                    w.s, w.da, w.db, w.diff, ' edge' if w.edge else ('  ' if abs(w.diff) <= args.rms_limit else ' !'),
                    w.lag * 1000.0 / self.a.rate, w.wave, '%s %+.2f' % (wb[1], wb[2]) if wb else ''))
            for label, clicks in (('A', self.clicks_a), ('B', self.clicks_b)):
                for kind, lst in (('steps', clicks[0]), ('isolated', clicks[1])):
                    if lst:
                        print('%s %s: %s' % (label, kind, ', '.join('%.3f s (%d)' % (f / self.a.rate, v)
                                                                    for f, v in lst[:40])))
        print('band   windows  median    90%     max    bias   (|B - A| dB; bias = mean of B - A)')
        for k, name in enumerate(NAMES):
            st = self.band[k]
            if st[0]:
                print('%-5s  %6d  %6.2f  %6.2f  %6.2f  %+6.2f' % ((name,) + st))


def row(label, st, within, limit, ok):
    return '%-34s %5d  %6.2f  %6.2f  %6.2f  %+6.2f  %5s  %4d/%-4d  %s' % (
        label, st[0], st[1], st[2], st[3], st[4], '%.1f' % limit, within, st[0], 'PASS' if ok else 'FAIL')


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument('a', help='the reference dump (emu)')
    p.add_argument('b', help='the dump under test (native)')
    p.add_argument('--floor', nargs=2, action='append', default=[], metavar=('X', 'Y'),
                   help='two runs of the same path: the run-to-run floor (repeatable)')
    p.add_argument('--from', dest='start', type=int, default=0, help='first second of A to compare')
    p.add_argument('--len', dest='length', type=int, default=0, help='seconds to compare')
    p.add_argument('--max-lag', type=int, default=20, help='global lag search, seconds (20)')
    p.add_argument('--drift', type=int, default=300, help='per-window lag search around the global lag, ms (300)')
    p.add_argument('--silence', type=float, default=-70.0, help='a window under this RMS is silent, dBFS (-70)')
    p.add_argument('--rms-limit', type=float, default=0.5)
    p.add_argument('--band-limit', type=float, default=1.0)
    p.add_argument('--step', type=int, default=12000, help='sample step counted as a "step" (12000)')
    p.add_argument('--click', type=int, default=4000, help='least sample step of an isolated click (4000)')
    p.add_argument('--same', type=float, default=0.9, help='waveform correlation of a "same samples" window (0.9)')
    p.add_argument('-v', '--verbose', action='store_true', help='every window and the clicks\' places')
    args = p.parse_args()
    if not hasattr(math, 'sumprod'):
        sys.exit('needs Python 3.12 or later (math.sumprod)')

    tracks = {}

    def track(path):
        if path not in tracks:
            tracks[path] = Track(path)
        return tracks[path]

    res = compare(track(args.a), track(args.b), args)
    res.report(args, args.verbose)
    floors = [compare(track(x), track(y), args) for x, y in args.floor]

    head = '%-34s %5s  %6s  %6s  %6s  %6s  %5s  %-9s  %s' % ('check', 'n', 'median', '90%', 'max', 'bias', 'limit',
                                                              'within', 'strict')
    print()
    print(head)
    print(row('RMS per second, dB', res.rms, res.rms_within, args.rms_limit, res.strict_rms))
    print(row('  windows with the same samples', res.rms_same, res.rms_same_within, args.rms_limit,
              res.rms_same[0] > 0 and res.rms_same[3] <= args.rms_limit))
    print(row('bands, worst per second, dB', res.band_worst, res.band_within, args.band_limit, res.strict_band))
    print(row('  windows with the same samples', res.band_same, res.band_same_within, args.band_limit,
              res.band_same[0] > 0 and res.band_same[3] <= args.band_limit))
    print(row('bands, every band and second, dB', res.band_all, res.band_all_within, args.band_limit, res.strict_band))
    print('%-34s A %d, B %d (extra %+d); isolated clicks A %d, B %d (extra %+d)%s  %s' % (
        'clicks: steps over %d' % args.step, res.steps[0], res.steps[1], res.steps[1] - res.steps[0],
        res.isolated[0], res.isolated[1], res.isolated[1] - res.isolated[0],
        '; %d edge windows' % len(res.edges) if res.edges else '', 'PASS' if res.strict_clicks else 'FAIL'))
    for f in floors:
        print()
        print('floor: %s (lag %+d ms, %d windows, %d edge)' % (f.name(), f.glag, len(f.wins), len(f.edges)))
        print(row('  RMS per second, dB', f.rms, f.rms_within, args.rms_limit, f.strict_rms))
        print(row('  bands, worst per second, dB', f.band_worst, f.band_within, args.band_limit, f.strict_band))
        print(row('  bands, every band and second, dB', f.band_all, f.band_all_within, args.band_limit, f.strict_band))
        print('  %-32s A %d, B %d (%+d); isolated A %d, B %d (%+d)' % (
            'clicks', f.steps[0], f.steps[1], f.steps[1] - f.steps[0], f.isolated[0], f.isolated[1],
            f.isolated[1] - f.isolated[0]))

    print()
    ok, verdict = judge(res, floors)
    print('VERDICT: ' + verdict)
    return 0 if ok else 1


def judge(res, floors):
    """(passes, text): the strict verdict, or where that fails whether B is inside the floor pairs' spread."""
    if res.strict:
        return True, "PASS (strict: 4.1's limits hold in every window)"
    strict = ', '.join(n for n, ok in (('RMS', res.strict_rms), ('bands', res.strict_band),
                                       ('clicks', res.strict_clicks)) if not ok)
    if not floors:
        return False, ("FAIL against 4.1's limits on %s (no --floor pair given: live runs differ run to run; compare "
                       "with an emu-vs-emu pair)" % strict)
    reasons = []

    def inside(label, mine, theirs, with_bias=True):
        med, p90, bias = max(t[1] for t in theirs), max(t[2] for t in theirs), max(abs(t[4]) for t in theirs)
        if mine[1] > med + 0.25:
            reasons.append('%s median %.2f dB over the floor %.2f + 0.25' % (label, mine[1], med))
        if mine[2] > p90 + 0.5:
            reasons.append('%s 90th percentile %.2f dB over the floor %.2f + 0.5' % (label, mine[2], p90))
        if with_bias and abs(mine[4]) > bias + 0.25:
            reasons.append('%s bias %+.2f dB outside the floor +-%.2f + 0.25' % (label, mine[4], bias))

    inside('RMS', res.rms, [f.rms for f in floors])
    inside('bands (worst per second)', res.band_worst, [f.band_worst for f in floors], False)
    # A band's bias against the largest bias any band shows in a floor pair: over 100 s two runs of one path differ
    # by a decibel or so in one band or another, not always the same one.
    band_bias = max(abs(f.band[k][4]) for f in floors for k in range(len(NAMES)) if f.band[k][0] >= 10)
    for k, name in enumerate(NAMES):
        if res.band[k][0] >= 10 and abs(res.band[k][4]) > band_bias + 0.5:
            reasons.append('band %s bias %+.2f dB outside the floor +-%.2f + 0.5' % (name, res.band[k][4], band_bias))
    if len(res.edges) > max(len(f.edges) for f in floors) + 1:
        reasons.append('%d edge windows, the floor has %d' % (len(res.edges), max(len(f.edges) for f in floors)))
    spread_steps = max(abs(f.steps[1] - f.steps[0]) for f in floors)
    spread_iso = max(abs(f.isolated[1] - f.isolated[0]) for f in floors)
    if res.steps[1] - res.steps[0] > spread_steps:
        reasons.append('%+d extra steps, the floor spread is %d' % (res.steps[1] - res.steps[0], spread_steps))
    if res.isolated[1] - res.isolated[0] > spread_iso:
        reasons.append('%+d extra isolated clicks, the floor spread is %d' % (res.isolated[1] - res.isolated[0],
                                                                                spread_iso))
    if reasons:
        return False, 'FAIL (strict fails on %s; outside the run-to-run floor: %s)' % (strict, '; '.join(reasons))
    return True, 'PASS within the run-to-run floor (strict fails on %s, as the same-path pair does)' % strict


if __name__ == '__main__':
    sys.exit(main())
