// The latency marks (rc_audio_mark.h).
#include "rc_audio_mark.h"
#include "rc_decomp.h"

#include "runtime/ps2_audio.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#else
#include <chrono>
#endif

namespace rc::audiomark {

namespace {

// The mark voice: the last voice the game's allocator hands out (GetFreeVoice goes lowest first; 46 is core 1's
// voice 22, reached only with 46 sounds at once), skipped while the game does use it.
constexpr int32_t kVoice = 46;
constexpr uint32_t kEntry = (static_cast<uint32_t>(kVoice - 0x18) << 1) | 1u, kCore = 1u, kBit = 1u << (kVoice - 0x18);
// Sound RAM below the game's first sample (SfxInit starts at 0x5000; the SPU2's input areas below it are unused).
constexpr uint32_t kSpuAddress = 0x4800u;
constexpr uint32_t kBlocks = 8u, kBytes = kBlocks * 16u; // 224 samples at 48 kHz: 4.7 ms; a whole 64-byte transfer
constexpr uint32_t kSetParam = 0x8010u, kSetSwitch = 0x8030u, kSetAddr = 0x8050u, kVoiceTrans = 0x80d0u,
                   kVoiceTransStatus = 0x80f0u;

struct State
{
    bool on = false, solo = true;
    int32_t every = 0, first = 600, count = -1, volume = 0x400;
    int32_t frame = 0, number = 0;
    bool uploaded = false;
    void (*nativeSink)(int) = nullptr;
};

State &state()
{
    static State s = [] {
        State st;
        const char *v = std::getenv("RC_AUDIO_MARK");
        if (!v || !*v)
            return st;
        int every = 0, first = 600, count = -1;
        const int got = std::sscanf(v, "%d,%d,%d", &every, &first, &count);
        if (got < 1 || every < 1)
        {
            std::fprintf(stderr, "[mark] RC_AUDIO_MARK=%s: expected <every>[,<first>[,<count>]] in sound frames\n", v);
            return st;
        }
        st.on = true;
        st.every = every;
        st.first = first < 2 ? 2 : first;
        st.count = count;
        if (const char *solo = std::getenv("RC_AUDIO_MARK_SOLO"); solo && *solo == '0')
            st.solo = false;
        if (const char *vol = std::getenv("RC_AUDIO_MARK_VOL"); vol && *vol)
        {
            const long n = std::strtol(vol, nullptr, 0);
            if (n >= 1 && n <= 0x3fff)
                st.volume = static_cast<int32_t>(n);
        }
        std::fprintf(stderr, "[mark] latency marks every %d sound frames from frame %d%s, volume %d\n", st.every, st.first,
                     st.solo ? ", alone (the game's effects and music at volume 0)" : ", over the game's sound", st.volume);
        return st;
    }();
    return s;
}

long long qpc()
{
#ifdef _WIN32
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return t.QuadPart;
#else
    return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
#endif
}

long long qpcFrequency()
{
#ifdef _WIN32
    LARGE_INTEGER f;
    QueryPerformanceFrequency(&f);
    return f.QuadPart;
#else
    return 1000000000ll;
#endif
}

template <typename... A>
int32_t sdRemote(uint32_t command, A... args)
{
    return guest_call<int32_t>(sym::sceSdRemote, 1, command, static_cast<int32_t>(args)...);
}

VoiceStruct &markVoice()
{
    return *static_cast<VoiceStruct *>(guest_host(sym::sfxVarG + 0x1268u + static_cast<uint32_t>(kVoice) * 0x18u));
}

// The sample: PS-ADPCM, filter 0, shift 0 (a nibble is the sample's top four bits), +0x7000 and -0x7000 for 24
// samples each, non-zero from its first sample. The first block marks the loop start, the last one ends the voice.
void upload()
{
    GuestFrame frame(0x100);
    const uint32_t source = frame.local<uint8_t>(0x40).address;
    auto *bytes = static_cast<uint8_t *>(guest_host(source));
    uint32_t sample = 0;
    for (uint32_t b = 0; b < kBlocks; ++b)
    {
        uint8_t *block = bytes + b * 16u;
        block[0] = 0x00;
        block[1] = b == 0u ? 0x04 : b + 1u == kBlocks ? 0x01 : 0x00;
        for (uint32_t i = 0; i < 14u; ++i)
        {
            const uint8_t low = (sample / 24u) % 2u == 0u ? 0x7 : 0x9;
            ++sample;
            const uint8_t high = (sample / 24u) % 2u == 0u ? 0x7 : 0x9;
            ++sample;
            block[2u + i] = static_cast<uint8_t>(low | (high << 4));
        }
    }
    guest_call(sym::FlushCache, 0);
    const uint32_t iop = guest_call<uint32_t>(sym::sceSifAllocIopHeap, kBytes);
    if (iop == 0u || guest_call<int32_t>(sym::sceSdTransToIOP, source, iop, kBytes, 1) == -1)
    {
        std::fprintf(stderr, "[mark] no IOP memory for the mark's sample: no marks\n");
        state().on = false;
        return;
    }
    const int32_t sent = sdRemote(kVoiceTrans, 1, 0, iop, kSpuAddress, kBytes);
    sdRemote(kVoiceTransStatus, 1, 1);
    guest_call(sym::sceSifFreeIopHeap, iop);
    std::fprintf(stderr, "[mark] sample sent to sound RAM 0x%x (%u bytes, result %d); voice %d (core %u voice %d)\n",
                 kSpuAddress, kBytes, sent, kVoice, kCore, kVoice - 0x18);
}

void play()
{
    State &s = state();
    if ((markVoice().wFlags & 1) != 0)
    {
        std::fprintf(stderr, "[mark] frame %d: the game is using voice %d, mark skipped\n", s.frame, kVoice);
        return;
    }
    // The voice as a mark needs it, each time (the game's pause and stop-all calls write every voice).
    sdRemote(kSetAddr, kEntry | 0x2040u, kSpuAddress);
    sdRemote(kSetParam, kEntry | 0x200u, 0x1000);
    sdRemote(kSetParam, kEntry | 0x000u, s.volume);
    sdRemote(kSetParam, kEntry | 0x100u, s.volume);
    const int number = s.number++;
    if (PS2AudioBackend::hostOutput())
    {
        if (s.nativeSink)
            s.nativeSink(number);
    }
    else
        PS2AudioBackend::armMark(number);
    const long long before = qpc();
    sdRemote(kSetSwitch, 0x1500u | kCore, kBit);
    const long long after = qpc();
    std::fprintf(stderr, "[mark] n=%d frame=%d qpc=%lld done=%lld freq=%lld\n", number, s.frame, before, after,
                 qpcFrequency());
}

} // namespace

bool on() { return state().on; }

void setNativeSink(void (*sink)(int number)) { state().nativeSink = sink; }

void frameStart()
{
    State &s = state();
    if (!s.on || !s.solo)
        return;
    sfxClass &sfx = G(sfxVarG);
    if (sfx.bMasterVol != 0)
    {
        sfx.bMasterVol = 0;
        sfx.masterVolChanged = 1;
    }
}

void frameEnd()
{
    State &s = state();
    if (!s.on)
        return;
    ++s.frame;
    if (!s.uploaded && s.frame >= s.first - 1)
    {
        s.uploaded = true;
        upload();
        return;
    }
    if (s.uploaded && s.frame >= s.first && (s.frame - s.first) % s.every == 0 && (s.count < 0 || s.number < s.count))
        play();
}

int32_t musicData(int32_t command, int32_t data)
{
    const State &s = state();
    return s.on && s.solo && command == 0xb0 ? 0 : data;
}

} // namespace rc::audiomark
