#!/usr/bin/env python3
"""Reads an RC_AUDIO_TRACE file (AUDIO_DESIGN.md batch 1; the format is in
third_party/ps2recomp/ps2xIOP/include/ps2x/iop/audio_trace.h).

  tools/audio_trace.py summary TRACE...        counts, rates, voices, transfers, SPU2 features, IOP/SPU2 time
  tools/audio_trace.py dump TRACE [--from S] [--to S] [--types rpc,write,pio,dma,irq,frame,text]
                                               the records as text (S: seconds of trace time)
  tools/audio_trace.py tables TRACE            the SPU2 writes made inside sceSdInit (0x8000), sceSdSetEffectAttr
                                               (0x8130) and sceSdClearEffectWorkArea (0x8150), per call
  tools/audio_trace.py check TRACE             replays the transfers into a 2 MB SPU2 RAM image and checks sizes add
                                               up; with TRACE.pcm, its length against the trace's sample clock
  tools/audio_trace.py align TRACE DUMP.wav    where a PS2X_AUDIO_DUMP starts on the trace's sample clock

Trace time is the SPU2's output sample (48 kHz) counted from the trace's start; a record's sample is "after that many
samples were rendered", so a replay renders up to it, then applies the record.
"""
import argparse
import collections
import struct
import sys

RATE = 48000
SDR_SID = 0x80000701
MUSIC_SID = 0x12345

FRAME, RPC_CALL, RPC_REPLY, SPU_WRITE, SPU_PIO, SPU_DMA, SPU_DMA_START, SPU_RESET, SPU_IRQ, TEXT, IOP_MEM = range(1, 12)
TYPE_NAMES = {FRAME: 'frame', RPC_CALL: 'rpc', RPC_REPLY: 'rpc', SPU_WRITE: 'write', SPU_PIO: 'pio', SPU_DMA: 'dma',
              SPU_DMA_START: 'dma', SPU_RESET: 'write', SPU_IRQ: 'irq', TEXT: 'text', IOP_MEM: 'rpc'}

SDR_COMMANDS = {
    0x8000: 'Init', 0x8010: 'SetParam', 0x8020: 'GetParam', 0x8030: 'SetSwitch', 0x8040: 'GetSwitch',
    0x8050: 'SetAddr', 0x8060: 'GetAddr', 0x8070: 'SetCoreAttr', 0x8080: 'GetCoreAttr', 0x8090: 'Note2Pitch',
    0x80a0: 'Pitch2Note', 0x80b0: 'ProcBatch', 0x80c0: 'ProcBatchEx', 0x80d0: 'VoiceTrans', 0x80e0: 'BlockTrans',
    0x80f0: 'VoiceTransStatus', 0x8100: 'BlockTransStatus', 0x8110: 'SetTransCallback', 0x8120: 'SetIRQCallback',
    0x8130: 'SetEffectAttr', 0x8140: 'GetEffectAttr', 0x8150: 'ClearEffectWorkArea', 0x8160: 'SetTransIntrHandler',
    0x8170: 'SetSpu2IntrHandler', 0x8180: 'ChangeThreadPriority',
}
MUSIC_COMMANDS = {
    0x8000: 'init', 0x8100: 'select file', 0x80e0: 'stream mode', 0x50: 'play channel', 0xc0: 'next size',
    0xd0: 'next last sector', 0x90: 'switch same place', 0x7ff0: 'switch at once', 0x8060: 'switch channel',
    0xa0: 'pause/resume', 0xb0: 'volume', 0x8070: 'stop', 0x8040: 'terminate',
}

# SPU2 registers, as offsets from 0x1F900000 within a core (core 1: +0x400).
VOICE_PARAM = ['VOLL', 'VOLR', 'PITCH', 'ADSR1', 'ADSR2', 'ENVX', 'VOLXL', 'VOLXR']
VOICE_ADDR = ['SSA.hi', 'SSA.lo', 'LSAX.hi', 'LSAX.lo', 'NAX.hi', 'NAX.lo']
CORE_REGS = {
    0x180: 'PMON.lo', 0x182: 'PMON.hi', 0x184: 'NON.lo', 0x186: 'NON.hi', 0x188: 'VMIXL.lo', 0x18A: 'VMIXL.hi',
    0x18C: 'VMIXEL.lo', 0x18E: 'VMIXEL.hi', 0x190: 'VMIXR.lo', 0x192: 'VMIXR.hi', 0x194: 'VMIXER.lo',
    0x196: 'VMIXER.hi', 0x198: 'MMIX', 0x19A: 'ATTR', 0x19C: 'IRQA.hi', 0x19E: 'IRQA.lo', 0x1A0: 'KON.lo',
    0x1A2: 'KON.hi', 0x1A4: 'KOFF.lo', 0x1A6: 'KOFF.hi', 0x1A8: 'TSA.hi', 0x1AA: 'TSA.lo', 0x1AC: 'DATA',
    0x1AE: 'DATA2', 0x1B0: 'ADMAS', 0x2E0: 'ESA.hi', 0x2E2: 'ESA.lo', 0x33C: 'EEA.hi', 0x33E: 'EEA.lo',
    0x340: 'ENDX.lo', 0x342: 'ENDX.hi', 0x344: 'STATX',
}
REVERB_ADDR = ['FB_SRC_A', 'FB_SRC_B', 'IIR_DEST_A0', 'IIR_DEST_A1', 'ACC_SRC_A0', 'ACC_SRC_A1', 'ACC_SRC_B0',
               'ACC_SRC_B1', 'IIR_SRC_A0', 'IIR_SRC_A1', 'IIR_DEST_B0', 'IIR_DEST_B1', 'ACC_SRC_C0', 'ACC_SRC_C1',
               'ACC_SRC_D0', 'ACC_SRC_D1', 'IIR_SRC_B1', 'IIR_SRC_B0', 'MIX_DEST_A0', 'MIX_DEST_A1', 'MIX_DEST_B0',
               'MIX_DEST_B1']
SHARED = ['MVOLL', 'MVOLR', 'EVOLL', 'EVOLR', 'AVOLL', 'AVOLR', 'BVOLL', 'BVOLR', 'MVOLXL', 'MVOLXR', 'IIR_ALPHA',
          'ACC_COEF_A', 'ACC_COEF_B', 'ACC_COEF_C', 'ACC_COEF_D', 'IIR_COEF', 'FB_ALPHA', 'FB_X', 'IN_COEF_L',
          'IN_COEF_R']


def reg_name(offset):
    """(core, name, voice) of an SPU2 register offset."""
    if offset >= 0x760:
        rel = offset - 0x760
        if rel < 0x50:
            core, index = divmod(rel, 0x28)
            if index // 2 < len(SHARED):
                return core, SHARED[index // 2], None
        return None, 'R%03X' % offset, None
    core, local = divmod(offset, 0x400)
    if local < 0x180:
        voice, param = divmod(local, 0x10)
        return core, VOICE_PARAM[param // 2], voice
    if 0x1C0 <= local < 0x1C0 + 24 * 0xC:
        voice, index = divmod(local - 0x1C0, 0xC)
        return core, VOICE_ADDR[index // 2], voice
    if 0x2E4 <= local < 0x2E4 + len(REVERB_ADDR) * 4:
        index, half = divmod(local - 0x2E4, 4)
        return core, REVERB_ADDR[index] + ('.lo' if half else '.hi'), None
    return core, CORE_REGS.get(local, 'R%03X' % local), None


def is_reverb(name):
    return (name.startswith(('ESA', 'EEA', 'EVOL', 'IIR', 'ACC', 'FB_', 'MIX_DEST', 'IN_COEF')) or
            name.split('.')[0] in REVERB_ADDR)


Record = collections.namedtuple('Record', 'type sample fields data')


def read(path):
    with open(path, 'rb') as f:
        blob = f.read()
    if blob[:8] != b'RCAUDTR1':
        sys.exit('%s: not an RC_AUDIO_TRACE file' % path)
    version, header, rate, cps = struct.unpack_from('<4I', blob, 8)
    if version != 1 or rate != RATE:
        sys.exit('%s: version %d, rate %d not known' % (path, version, rate))
    pos = header
    end = len(blob)
    while pos + 8 <= end:
        rtype, _flags, _zero, size = struct.unpack_from('<BBHI', blob, pos)
        pos += 8
        if pos + size > end:
            break  # a run cut off mid-record
        body = blob[pos:pos + size]
        pos += size
        if rtype == FRAME:
            f = struct.unpack_from('<IQQQQQQI', body)
            yield Record(rtype, f[2], dict(frame=f[0], ee=f[1], host=f[3], iop=f[4], spu=f[5], rpc=f[6], rpcs=f[7]), b'')
        elif rtype == RPC_CALL:
            f = struct.unpack_from('<IIQQ7I', body)
            yield Record(rtype, f[3], dict(seq=f[0], frame=f[1], ee=f[2], sid=f[4], fn=f[5], mode=f[6], send=f[7],
                                           send_size=f[8], recv=f[9], recv_size=f[10]), body[52:])
        elif rtype == RPC_REPLY:
            f = struct.unpack_from('<IIQQ4IQ', body)
            yield Record(rtype, f[3], dict(seq=f[0], frame=f[1], ee=f[2], sid=f[4], fn=f[5], handled=f[6],
                                           recv_size=f[7], host=f[8]), body[48:])
        elif rtype == SPU_WRITE:
            s, off, val = struct.unpack_from('<QHH', body)
            yield Record(rtype, s, dict(offset=off, value=val), b'')
        elif rtype == SPU_PIO:
            s, core, addr = struct.unpack_from('<QII', body)
            yield Record(rtype, s, dict(core=core, address=addr), body[16:])
        elif rtype == SPU_DMA:
            s, core, to_spu, addr, size = struct.unpack_from('<QIIII', body)
            yield Record(rtype, s, dict(core=core, to_spu=to_spu, address=addr, bytes=size), body[24:])
        elif rtype == SPU_DMA_START:
            s, core, auto = struct.unpack_from('<QII', body)
            yield Record(rtype, s, dict(core=core, auto=auto), b'')
        elif rtype == SPU_RESET:
            (s,) = struct.unpack_from('<Q', body)
            yield Record(rtype, s, {}, b'')
        elif rtype == SPU_IRQ:
            s, info = struct.unpack_from('<QH', body)
            yield Record(rtype, s, dict(irqinfo=info), b'')
        elif rtype == TEXT:
            (s,) = struct.unpack_from('<Q', body)
            yield Record(rtype, s, dict(text=body[8:].decode('ascii', 'replace')), b'')
        elif rtype == IOP_MEM:  # what an RPC names by address (ProcBatch's records), before its call record
            s, addr, size = struct.unpack_from('<QII', body)
            yield Record(rtype, s, dict(address=addr, bytes=size), body[16:])


def words(data):
    return struct.unpack('<%dI' % (len(data) // 4), data[:len(data) // 4 * 4])


def sdr_command(rec):
    """sceSdRemote(1, command, args...): libsdr sends the command as the RPC number and the arguments as words."""
    return rec.fields['fn']


def rpc_label(sid, fn):
    if sid == SDR_SID:
        # SetEffectAttr and GetEffectAttr carry the core in the command's low bit.
        name = SDR_COMMANDS.get(fn) or (SDR_COMMANDS.get(fn & ~1, '?') + ' core 1')
        return 'sdr %04x %s' % (fn, name)
    if sid == MUSIC_SID:
        return 'mus %04x %s' % (fn, MUSIC_COMMANDS.get(fn, '?'))
    return '%x %x' % (sid, fn)


def fmt_record(r):
    t = '%9.4f %10d' % (r.sample / RATE, r.sample)
    f = r.fields
    if r.type == FRAME:
        return '%s frame %d ee=%d host %.2f ms iop %.3f spu %.3f rpc %.3f (%d)' % (
            t, f['frame'], f['ee'], f['host'] / 1e6, f['iop'] / 1e6, f['spu'] / 1e6, f['rpc'] / 1e6, f['rpcs'])
    if r.type == RPC_CALL:
        return '%s call #%d f%d %s mode %d send %d [%s] recv %d' % (
            t, f['seq'], f['frame'], rpc_label(f['sid'], f['fn']), f['mode'], f['send_size'],
            ' '.join('%x' % w for w in words(r.data[:64])), f['recv_size'])
    if r.type == RPC_REPLY:
        return '%s reply #%d %s [%s] %.3f ms' % (
            t, f['seq'], rpc_label(f['sid'], f['fn']), ' '.join('%x' % w for w in words(r.data[:32])), f['host'] / 1e6)
    if r.type == SPU_WRITE:
        core, name, voice = reg_name(f['offset'])
        where = ('c%d ' % core if core is not None else '') + ('v%-2d ' % voice if voice is not None else '')
        return '%s write %03x %s%s = %04x' % (t, f['offset'], where, name, f['value'])
    if r.type == SPU_PIO:
        return '%s pio c%d @%05x %d halfwords' % (t, f['core'], f['address'], len(r.data) // 2)
    if r.type == SPU_DMA:
        return '%s dma c%d %s @%05x %d bytes' % (t, f['core'], 'to SPU2' if f['to_spu'] else 'from SPU2',
                                                f['address'], f['bytes'])
    if r.type == SPU_DMA_START:
        return '%s dma start c%d%s' % (t, f['core'], ' (auto DMA)' if f['auto'] else '')
    if r.type == SPU_RESET:
        return '%s SPU2 reset' % t
    if r.type == SPU_IRQ:
        return '%s irq info %x' % (t, f['irqinfo'])
    if r.type == TEXT:
        return '%s text %s' % (t, f['text'])
    if r.type == IOP_MEM:
        return '%s mem @%06x %d bytes [%s]' % (t, f['address'], f['bytes'], ' '.join('%x' % w for w in words(r.data[:64])))
    return '%s type %d' % (t, r.type)


def cmd_dump(args):
    types = set(args.types.split(',')) if args.types else None
    lo = args.start * RATE if args.start is not None else -1
    hi = args.to * RATE if args.to is not None else float('inf')
    out = sys.stdout
    for r in read(args.trace):
        if r.sample < lo or r.sample > hi:
            continue
        if types and TYPE_NAMES.get(r.type) not in types:
            continue
        out.write(fmt_record(r) + '\n')


class Stats:
    def __init__(self):
        self.first = None
        self.last = 0
        self.frames = 0
        self.frame_iop = []
        self.init_kon = 0
        self.sdr_entries = collections.Counter()
        self.batch_sizes = []
        self.frame_first = None
        self.frame_last = 0
        self.host = self.iop = self.spu = self.rpc_ns = 0
        self.rpcs = collections.Counter()
        self.replies = collections.defaultdict(collections.Counter)
        self.sdr_args = collections.defaultdict(collections.Counter)
        self.music_args = collections.defaultdict(list)
        self.writes = collections.Counter()
        self.values = collections.defaultdict(collections.Counter)
        self.kon = collections.Counter()
        self.koff = collections.Counter()
        self.voices_on = set()
        self.pitch = collections.Counter()
        self.adsr = collections.Counter()
        self.dma = collections.Counter()
        self.dma_bytes = collections.Counter()
        self.dma_sizes = collections.Counter()
        self.pio = collections.Counter()
        self.pio_runs = collections.Counter()
        self.irq = 0
        self.resets = 0
        self.scenes = []

    def span(self):
        return max(self.last - (self.first or 0), 1) / RATE


# sceSdSetParam / sceSdSetSwitch / sceSdSetAddr entries: register in bits 8-15, a core-wide parameter (0x80) or a
# voice (bits 1-5) and the core (bit 0).
PARAM_NAMES = {0x00: 'VOLL', 0x01: 'VOLR', 0x02: 'PITCH', 0x03: 'ADSR1', 0x04: 'ADSR2', 0x09: 'MVOLL', 0x0a: 'MVOLR',
               0x0b: 'EVOLL', 0x0c: 'EVOLR', 0x0d: 'AVOLL', 0x0e: 'AVOLR', 0x0f: 'BVOLL', 0x10: 'BVOLR'}
SWITCH_NAMES = {0x13: 'PMON', 0x14: 'NON', 0x15: 'KON', 0x16: 'KOFF', 0x17: 'ENDX', 0x18: 'VMIXL', 0x19: 'VMIXEL',
                0x1a: 'VMIXR', 0x1b: 'VMIXER'}
ADDR_NAMES = {0x1c: 'ESA', 0x1d: 'EEA', 0x1e: 'TSA', 0x1f: 'IRQA', 0x20: 'SSA', 0x21: 'LSAX', 0x22: 'NAX'}


def entry_name(fn, entry):
    reg = entry >> 8 & 0xff
    if fn in (0x8010, 0x8020):
        name = PARAM_NAMES.get(reg, 'param %02x' % reg)
    elif fn in (0x8030, 0x8040):
        name = SWITCH_NAMES.get(reg, 'switch %02x' % reg)
    else:
        name = ADDR_NAMES.get(reg, 'addr %02x' % reg)
    return '%s %s c%d' % (SDR_COMMANDS[fn], name, entry & 1)


def collect(path):
    st = Stats()
    in_init = None
    for r in read(path):
        if st.first is None:
            st.first = r.sample
        st.last = max(st.last, r.sample)
        f = r.fields
        if r.type == FRAME:
            st.frames += 1
            if st.frame_first is None:
                st.frame_first = r.sample
            st.frame_last = r.sample
            st.host += f['host']
            st.iop += f['iop']
            st.spu += f['spu']
            st.rpc_ns += f['rpc']
            st.frame_iop.append(f['iop'])
        elif r.type == RPC_CALL:
            key = (f['sid'], f['fn'])
            st.rpcs[key] += 1
            w = words(r.data)
            if f['sid'] == SDR_SID and len(w) > 3:
                if f['fn'] in (0x8010, 0x8020, 0x8030, 0x8040, 0x8050, 0x8060):
                    st.sdr_entries[entry_name(f['fn'], w[1])] += 1
                elif f['fn'] == 0x80b0:
                    st.batch_sizes.append(w[3])
                if f['fn'] == 0x8000:
                    in_init = f['seq']
            if f['sid'] == MUSIC_SID:
                st.music_args[f['fn']].append(w[0] if w else None)
        elif r.type == RPC_REPLY:
            if f['seq'] == in_init:
                in_init = None
            st.replies[(f['sid'], f['fn'])][words(r.data)[0] if len(r.data) >= 4 else None] += 1
        elif r.type == SPU_WRITE:
            off, val = f['offset'], f['value']
            core, name, voice = reg_name(off)
            st.writes[(core, name)] += 1
            if voice is None:
                st.values[(core, name)][val] += 1
            if in_init is not None and name.startswith(('KON', 'KOFF')):
                st.init_kon += 1
            elif name in ('KON.lo', 'KON.hi', 'KOFF.lo', 'KOFF.hi'):
                base = 0 if name.endswith('lo') else 16
                for bit in range(16):
                    if val >> bit & 1:
                        v = core * 24 + base + bit
                        (st.kon if name.startswith('KON') else st.koff)[v] += 1
                        if name.startswith('KON'):
                            st.voices_on.add(v)
            elif name == 'PITCH':
                st.pitch[(voice + 24 * core == 23 or voice + 24 * core == 47, val)] += 1
            elif name in ('ADSR1', 'ADSR2'):
                st.adsr[(name, val)] += 1
        elif r.type == SPU_PIO:
            # By 2 KB half-ring (0x400 halfwords), the unit MUSICIRX refills at each IRQ.
            st.pio[(f['core'], f['address'] >> 10)] += len(r.data)
            st.pio_runs[f['core']] += 1
        elif r.type == SPU_DMA:
            key = (f['core'], 'to' if f['to_spu'] else 'from')
            st.dma[key] += 1
            st.dma_bytes[key] += f['bytes']
            st.dma_sizes[f['bytes']] += 1
        elif r.type == SPU_IRQ:
            st.irq += 1
        elif r.type == SPU_RESET:
            st.resets += 1
        elif r.type == TEXT:
            st.scenes.append((r.sample, f['text']))
    return st


def cmd_summary(args):
    for path in args.trace:
        st = collect(path)
        span = st.span()
        print('== %s' % path)
        fspan = max((st.frame_last - (st.frame_first or 0)) / RATE, 1e-9)
        print('trace time %.1f s (samples %d to %d), %d game frames (%.1f a second), %d SPU2 resets' % (
            span, st.first or 0, st.last, st.frames, st.frames / fspan, st.resets))
        if st.scenes:
            print('scenes: ' + ', '.join('%.1f s %s' % (s / RATE, t.split()[-1]) for s, t in st.scenes))
        if st.frames:
            n = st.frames
            print('host time a game frame: %.3f ms; IOP (interpreter + SPU2) %.3f ms = %.1f%%, of it SPU2 render %.3f ms;'
                  ' sound RPCs %.3f ms' % (st.host / n / 1e6, st.iop / n / 1e6, 100.0 * st.iop / max(st.host, 1),
                                           st.spu / n / 1e6, st.rpc_ns / n / 1e6))
            print('  per second of trace: IOP %.1f ms, SPU2 render %.1f ms, interpreter %.1f ms' % (
                st.iop / fspan / 1e6, st.spu / fspan / 1e6, (st.iop - st.spu) / fspan / 1e6))
            q = sorted(st.frame_iop)
            print('  IOP time a frame: median %.3f ms, 99th percentile %.3f ms, longest %.3f ms' % (
                q[len(q) // 2] / 1e6, q[min(len(q) - 1, len(q) * 99 // 100)] / 1e6, q[-1] / 1e6))
        print('RPCs (count, per second, per game frame):')
        for (sid, fn), count in sorted(st.rpcs.items()):
            replies = st.replies.get((sid, fn), {})
            common = ', '.join('%s x%d' % ('%x' % k if k is not None else '-', c) for k, c in replies.most_common(3))
            print('  %-34s %7d %8.2f/s %6.3f/frame  replies: %s' % (
                rpc_label(sid, fn), count, count / span, count / max(st.frames, 1), common))
        print('sdrdrv entries (SetParam / SetSwitch / SetAddr and the Get calls; batched writes not included):')
        for name, c in sorted(st.sdr_entries.items()):
            print('  %-32s %7d %8.2f/s' % (name, c, c / span))
        if st.batch_sizes:
            print('  ProcBatch: %d batches, %.1f writes each on average, at most %d' % (
                len(st.batch_sizes), sum(st.batch_sizes) / len(st.batch_sizes), max(st.batch_sizes)))
        for fn in sorted(st.music_args):
            vals = st.music_args[fn]
            shown = ', '.join('%x' % v if v is not None else '-' for v in vals[:12])
            print('  music %04x data: %s%s' % (fn, shown, ' ...' if len(vals) > 12 else ''))
        kon = sum(st.kon.values())
        koff = sum(st.koff.values())
        print('voices keyed on (the KON/KOFF writes inside sceSdInit, %d, left out): %d (%s); key-ons %d (%.2f/s), '
              'key-offs %d (%.2f/s)' % (st.init_kon, len(st.voices_on), voice_list(st.voices_on), kon, kon / span,
                                        koff, koff / span))
        busiest = ', '.join('v%d x%d' % (v, c) for v, c in st.kon.most_common(8))
        print('  most keyed: %s' % busiest)
        music = sum(c for (is_music, _), c in st.pitch.items() if is_music)
        fx = sum(c for (is_music, _), c in st.pitch.items() if not is_music)
        print('PITCH writes: %d effects (%.1f/s), %d music voices' % (fx, fx / span, music))
        mp = collections.Counter({v: c for (m, v), c in st.pitch.items() if m})
        print('  music voice pitches: %s' % ', '.join('%04x (%.0f Hz) x%d' % (v, v * RATE / 4096, c)
                                                     for v, c in mp.most_common(4)))
        fp = collections.Counter({v: c for (m, v), c in st.pitch.items() if not m})
        print('  effect pitches, most written: %s' % ', '.join('%04x (%.0f Hz) x%d' % (v, v * RATE / 4096, c)
                                                              for v, c in fp.most_common(6)))
        print('  distinct effect pitch values %d, range %s' % (
            len(fp), '%04x-%04x' % (min(fp), max(fp)) if fp else '-'))
        print('ADSR values written: %s' % (', '.join('%s=%04x x%d' % (n, v, c) for (n, v), c in
                                                    sorted(st.adsr.items())) or 'none'))
        vol = st.writes.get
        per_voice = collections.Counter()
        for (core, name), c in st.writes.items():
            if name in VOICE_PARAM or name in VOICE_ADDR:
                per_voice[name] += c
        print('voice register writes: %s' % ', '.join('%s %d (%.1f/s)' % (n, c, c / span)
                                                     for n, c in sorted(per_voice.items())))
        print('core registers (writes; values):')
        for (core, name), c in sorted(st.writes.items(), key=lambda kv: (kv[0][0] if kv[0][0] is not None else 9,
                                                                         kv[0][1])):
            if name in VOICE_PARAM or name in VOICE_ADDR or name == 'DATA':
                continue
            values = st.values.get((core, name), {})
            shown = ', '.join('%04x x%d' % (v, n) for v, n in values.most_common(4))
            more = ' (+%d more)' % (len(values) - 4) if len(values) > 4 else ''
            print('  %s%-12s %6d  %s%s' % ('c%d ' % core if core is not None else '   ', name, c, shown, more))
        features = []
        rev = sorted({n for (_, n) in st.writes if is_reverb(n)})
        features.append('reverb/effect registers: %s' % (', '.join(rev) if rev else 'none'))
        for name, what in (('NON', 'noise'), ('PMON', 'pitch modulation')):
            vals = collections.Counter()
            for (core, n), c in st.values.items():
                if n.startswith(name):
                    vals.update(c)
            features.append('%s (%s): %s' % (what, name, ', '.join('%04x x%d' % kv for kv in vals.items()) or
                                            'never written'))
        for line in features:
            print(line)
        print('transfers:')
        for key in sorted(st.dma):
            print('  DMA core %d %s SPU2: %d transfers, %d bytes' % (key[0], key[1], st.dma[key], st.dma_bytes[key]))
        print('  DMA sizes: %s' % ', '.join('%d x%d' % kv for kv in st.dma_sizes.most_common(10)))
        for core in sorted(st.pio_runs):
            total = sum(c for (k, _), c in st.pio.items() if k == core)
            print('  PIO (data port) core %d: %d bytes in %d records, %.0f bytes/s' % (
                core, total, st.pio_runs[core], total / span))
            halves = sorted((h, c) for (k, h), c in st.pio.items() if k == core)
            print('    by 2 KB half (SPU2 byte address: bytes): %s' % ', '.join(
                '%06x: %d' % (h << 11, c) for h, c in halves[:16]) + (' ...' if len(halves) > 16 else ''))
        print('SPU2 IRQs: %d (%.1f/s)' % (st.irq, st.irq / span))
        print()


def voice_list(voices):
    out = []
    for core in (0, 1):
        vs = sorted(v - 24 * core for v in voices if v // 24 == core)
        if vs:
            out.append('core %d: %s' % (core, ranges(vs)))
    return '; '.join(out)


def ranges(vs):
    out = []
    start = prev = vs[0]
    for v in vs[1:] + [None]:
        if v is not None and v == prev + 1:
            prev = v
            continue
        out.append('%d' % start if start == prev else '%d-%d' % (start, prev))
        if v is not None:
            start = prev = v
    return ','.join(out)


def cmd_tables(args):
    wanted = {0x8000, 0x8130, 0x8150, 0x8070}
    current = None
    shown = collections.Counter()
    for r in read(args.trace):
        f = r.fields
        if r.type == RPC_CALL and f['sid'] == SDR_SID and f['fn'] in wanted:
            current = f['seq']
            shown[f['fn']] += 1
            print('# %s args [%s] at %.4f s, frame %d' % (rpc_label(f['sid'], f['fn']),
                                                          ' '.join('%x' % w for w in words(r.data)[:6]),
                                                          r.sample / RATE, f['frame']))
            continue
        if current is None:
            continue
        if r.type == RPC_REPLY and f['seq'] == current:
            print('# end (reply [%s])\n' % ' '.join('%x' % w for w in words(r.data)[:2]))
            current = None
        elif r.type in (SPU_WRITE, SPU_DMA_START, SPU_IRQ):
            print(fmt_record(r))
        elif r.type == SPU_PIO:
            print('%s: %s' % (fmt_record(r), ' '.join('%04x' % h for h in
                                                       struct.unpack('<%dH' % (len(r.data) // 2), r.data))))
        elif r.type == SPU_DMA:
            zero = not any(r.data)
            print('%s: %s' % (fmt_record(r), 'all zero' if zero else r.data[:32].hex() + ' ...'))


def cmd_check(args):
    ram = bytearray(2 << 20)
    tsa = [0, 0]
    dma_bytes = pio_bytes = 0
    problems = 0
    last_sample = -1
    for r in read(args.trace):
        f = r.fields
        if r.sample < last_sample and r.type != TEXT:
            problems += 1
            if problems < 10:
                print('time goes back at %s' % fmt_record(r))
        last_sample = max(last_sample, r.sample)
        if r.type == SPU_WRITE:
            core, name, _ = reg_name(f['offset'])
            if name == 'TSA.hi':
                tsa[core] = (f['value'] & 0xF) << 16 | tsa[core] & 0xFFFF
            elif name == 'TSA.lo':
                tsa[core] = tsa[core] & 0xF0000 | f['value']
        elif r.type == SPU_PIO:
            if f['address'] != tsa[f['core']]:
                problems += 1
                print('PIO at %05x but TSA %05x: %s' % (f['address'], tsa[f['core']], fmt_record(r)))
            for i in range(0, len(r.data), 2):
                a = (f['address'] + i // 2) & 0xFFFFF
                ram[a * 2:a * 2 + 2] = r.data[i:i + 2]
            tsa[f['core']] = (f['address'] + len(r.data) // 2) & 0xFFFFF
            pio_bytes += len(r.data)
        elif r.type == SPU_DMA:
            if f['address'] != tsa[f['core']]:
                problems += 1
                print('DMA at %05x but TSA %05x: %s' % (f['address'], tsa[f['core']], fmt_record(r)))
            if f['to_spu']:
                if len(r.data) != f['bytes']:
                    problems += 1
                    print('DMA data %d bytes, header says %d: %s' % (len(r.data), f['bytes'], fmt_record(r)))
                for i in range(0, len(r.data) - 1, 2):
                    a = (f['address'] + i // 2) & 0xFFFFF
                    ram[a * 2:a * 2 + 2] = r.data[i:i + 2]
                dma_bytes += len(r.data)
            tsa[f['core']] = (f['address'] + f['bytes'] // 2) & 0xFFFFF
        elif r.type == SPU_RESET:
            ram = bytearray(2 << 20)
            tsa = [0, 0]
    used = sum(1 for i in range(0, len(ram), 2048) if any(ram[i:i + 2048]))
    print('%s: DMA %d bytes, PIO %d bytes into SPU2 RAM; %d of 1024 2 KB pages non-zero at the end; '
          'last record at sample %d (%.1f s); %d problems' % (args.trace, dma_bytes, pio_bytes, used, last_sample,
                                                               last_sample / RATE, problems))
    try:
        with open(args.trace + '.pcm', 'rb') as f:
            f.seek(0, 2)
            frames = f.tell() // 4
        print('PCM: %d frames (%.1f s); the trace\'s last record is at sample %d: %s' % (
            frames, frames / RATE, last_sample,
            'consistent (PCM covers it, within one 512-frame chunk)' if frames + 512 >= last_sample else
            'PCM short'))
    except OSError:
        pass
    if args.ram:
        with open(args.ram, 'wb') as f:
            f.write(ram)
        print('SPU2 RAM image written to %s' % args.ram)
    return 1 if problems else 0


def cmd_align(args):
    # The PCM after the 44-byte header (a run that did not close the audio device leaves the header zero).
    with open(args.dump, 'rb') as f:
        dump = f.read()[44:44 + RATE * 120 * 4]
    with open(args.trace + '.pcm', 'rb') as f:
        pcm = f.read()
    # The first stretch of the dump with sound in it, found in the trace's PCM.
    start = next((i for i in range(0, len(dump) - 4, 4) if dump[i:i + 4] != b'\0\0\0\0'), None)
    if start is None:
        print('the dump is silent')
        return 1
    probe = dump[start:start + 4096]
    at = pcm.find(probe)
    while at != -1 and at % 4:
        at = pcm.find(probe, at + 1)
    if at == -1:
        print('the dump\'s first sound (dump frame %d) is not in the trace PCM' % (start // 4))
        return 1
    offset = (at - start) // 4
    print('dump frame 0 = trace sample %d (%.4f s); the dump\'s first sound at dump frame %d' % (
        offset, offset / RATE, start // 4))
    n = min(len(dump) - start, len(pcm) - at)
    same = dump[start:start + n] == pcm[at:at + n]
    print('the next %d frames are %s' % (n // 4, 'identical' if same else 'NOT identical'))
    return 0


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest='cmd', required=True)
    p = sub.add_parser('summary')
    p.add_argument('trace', nargs='+')
    p = sub.add_parser('dump')
    p.add_argument('trace')
    p.add_argument('--from', dest='start', type=float)
    p.add_argument('--to', type=float)
    p.add_argument('--types')
    p = sub.add_parser('tables')
    p.add_argument('trace')
    p = sub.add_parser('check')
    p.add_argument('trace')
    p.add_argument('--ram', help='write the final SPU2 RAM image here')
    p = sub.add_parser('align')
    p.add_argument('trace')
    p.add_argument('dump')
    args = ap.parse_args()
    return {'summary': cmd_summary, 'dump': cmd_dump, 'tables': cmd_tables, 'check': cmd_check,
            'align': cmd_align}[args.cmd](args) or 0


if __name__ == '__main__':
    sys.exit(main())
