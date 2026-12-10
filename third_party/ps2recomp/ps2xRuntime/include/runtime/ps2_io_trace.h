#pragma once
// RC: the pad and memory card traces (PADS_CARD_DESIGN.md 5.1 and 5.2, batch PC1), test aids, off unless named:
// - RC_PAD_TRACE=<file>: per logic frame (the game's InputSnapshot), every libpad call (arguments, return value, the 32
//   bytes scePadRead writes), the game's key bytes, analog bytes, pressure bytes and pad states after the snapshot,
//   and every analog throttle value the game reads. tools/pad_trace_diff.py compares two.
// - RC_CARD_TRACE=<file>: every libmc call (logic frame, field, arguments, path, return value, the command's result
//   and what sceMcSync answers; a hash of the bytes read or written; the directory entries listed, without dates).
// Lines are text, written as they happen (flushed at each logic frame and each card call, so a crash keeps them).
//
// Pad trace lines:
//   F <frame> <field>                      a logic frame begins (InputSnapshot), field = the video field counter
//   C <name> <a0> <a1> <a2> <a3> = <ret> [<32 bytes hex>]  a libpad call (the bytes for scePadRead's buffer)
//   S <ps0> <ps1> k=<32 bytes> a=<8 bytes> p=<32 bytes>  the game's state after InputSnapshot
//   T <player> <accelerate> <brake>        a throttle read (ps2_input_bindings::throttle)
// Card trace lines:
//   M <frame> <field> <name> <arguments> = <ret> [cmd=<n> res=<n>] [<details>]

#include <atomic>
#include <cstdint>

namespace ps2_io_trace
{
    bool padOn();
    bool cardOn();
    void padLine(const char *format, ...)
#if defined(__GNUC__)
        __attribute__((format(printf, 1, 2)))
#endif
        ;
    void cardLine(const char *format, ...)
#if defined(__GNUC__)
        __attribute__((format(printf, 1, 2)))
#endif
        ;

    // The video field counter (gs vsyncTick), set by the runtime.
    void setFieldCounter(const std::atomic<uint64_t> *counter);
    uint64_t field();

    // The game's logic frame: called at the start of InputSnapshot (counts always; writes the F line with the pad
    // trace on). The card trace stamps its lines with it.
    void beginLogicFrame();
    uint64_t logicFrame();
    // The game's state after InputSnapshot (S line). keys and pressure 32 bytes each, analog 8.
    void padState(int32_t state0, int32_t state1, const uint8_t *keys, const uint8_t *analog, const uint8_t *pressure);

    // 64-bit FNV-1a of a byte range (the card trace's data hashes).
    uint64_t hashBytes(const uint8_t *data, uint32_t size);
}
