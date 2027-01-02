// The Steam Controller speaker, the game's side (rc_speaker.h, CONTROLLER_FX_DESIGN.md section 6).
//
// The samples: the game sends its sound banks to the sound chip's RAM as PS-ADPCM (BBTransferSRAM: the generic effects
// and each level's; SfxLoad: single VAG files). The bytes are copied here on the way, into a host image of that RAM, so
// an effect (sfxVarG.effectList[n]: address, size, loop, rate) can be decoded to 16-bit PCM when it is first played
// (the SPU2's block decoder, as ps2xIOP's IopSpu2::decodeBlock) and kept until the next upload.
//
// The plays: SfxPlay tells played() each play it starts. Which controller gets it:
//   - a menu sound (0x43 back, 0x44 move, 0x45 select, 0x46) with no position: the pad that pressed (padfx::menuPort);
//   - a sound placed at a human player's car (RevSfxPlay3D's position is that car's): that player's controller
//     (in split screen only the play for that player's own camera: the game plays a car's engine for each camera);
//   - a pickup taken and the last lap's sound (SfxPlay calls with the car known): that player's controller;
//   - a sound with no position during a race (the start lights, the finish): every human player's controller;
//   - everything else (other cars, ambient sounds, weapons in flight): none.
// A looping effect is followed each frame while the game's play lives (its pitch and volume as the game moves them)
// and stops with it; the engine is one of those, at a low volume under the one-shots.
//
// RC_SPEAKER_LOG=1 logs every play SfxPlay starts and where it went. RC_SPEAKER_DUMP=<folder> writes every effect of
// the banks in memory as <folder>\sfx_<n>.wav (16-bit mono at the rate the game plays it at pitch 0x100) once after
// each upload, for checking the decoder by ear and by eye.
#include "rc_speaker.h"
#include "rc_decomp.h"
#include "rc_players.h"
#include "rc_padfx.h"
#include "rc_settings.h"

#include "runtime/ps2_padfx.h"
#include "runtime/ps2_steamhap.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <unordered_map>
#include <vector>

namespace rc::speaker {

namespace {

constexpr uint32_t kSpuBytes = 0x200000u; // the SPU2's 2 MB
constexpr int kEffects = 140, kPlays = 48;
// The sound chip steps through a sample at pitch * 48000 / 4096 samples a second (the game's rate multiplier assumes
// 44100, so every effect plays a little fast on the console, and here).
constexpr double kPitchHz = 48000.0 / 4096.0;
// Levels on the pads: a one-shot at the game's full volume, and the loops under it.
constexpr float kGain = 1.6f, kLoopGain = 0.5f, kEngineGain = 0.22f;
// A loop the game stops fades as the game fades it: SfxStop's five frames.
constexpr uint32_t kStopMs = 80;

std::vector<uint8_t> g_spu;                                       // the host image (empty until the first upload)
std::unordered_map<uint32_t, ps2_steamhap::ClipRef> g_clips;      // decoded, by SPU address
bool g_dumpDue = false;
uint32_t g_position = 0;
int g_camera = -1;
uint8_t g_endFlags = 0; // the last decode's end block flags (1 end, 2 repeat; 0: it ran to the effect's size)

// A looping play being followed.
struct Loop
{
    bool on = false;
    int sample = 0;
    unsigned ports = 0;
    uint32_t tag = 0;
    float gain = 0;
    ps2_steamhap::ClipRef clip;
};
Loop g_loops[kPlays];
uint32_t g_serial = 0;

const char *envValue(const char *name)
{
    const char *v = std::getenv(name);
    return v && *v ? v : nullptr;
}
bool logOn()
{
    static const bool on = [] { const char *v = envValue("RC_SPEAKER_LOG"); return v && *v != '0'; }();
    return on;
}
// RC_SPEAKER_ENGINE=0: the engine loop is left out (the other sounds stay), to compare by hand.
bool engineOn()
{
    static const bool on = [] { const char *v = envValue("RC_SPEAKER_ENGINE"); return !v || *v != '0'; }();
    return on;
}
const char *dumpDir()
{
    static const char *dir = envValue("RC_SPEAKER_DUMP");
    return dir;
}

const EffectStruct &effect(int n) { return G(sfxVarG).effectList[n]; }
const PlayStruct &play(int id) { return G(sfxVarG).playList[id]; }

// An effect decoded: PS-ADPCM, 16 bytes a block (shift and filter, flags, 28 samples of 4 bits), to the block flagged
// as the end or the effect's size.
ps2_steamhap::ClipRef decode(const EffectStruct &ef)
{
    const uint32_t address = static_cast<uint32_t>(ef.dwAddr), size = static_cast<uint32_t>(ef.dwSize);
    if (g_spu.empty() || size < 16u || address >= kSpuBytes || size > kSpuBytes - address)
        return nullptr;
    if (const auto found = g_clips.find(address); found != g_clips.end())
        return found->second;
    static constexpr int32_t kFirst[5] = {0, 60, 115, 98, 122}, kSecond[5] = {0, 0, -52, -55, -60};
    auto clip = std::make_shared<ps2_steamhap::Clip>();
    clip->pcm.reserve(size / 16u * 28u);
    int32_t h1 = 0, h2 = 0;
    g_endFlags = 0;
    for (uint32_t at = address; at + 16u <= address + size; at += 16u)
    {
        const uint8_t *block = &g_spu[at];
        const uint32_t predictor = block[0] >> 4, shift = block[0] & 0xfu;
        const uint8_t flags = block[1];
        const int32_t c1 = predictor < 5 ? kFirst[predictor] : 0, c2 = predictor < 5 ? kSecond[predictor] : 0;
        if ((flags & 4u) != 0 && clip->loopStart < 0)
            clip->loopStart = static_cast<int>(clip->pcm.size());
        for (int i = 0; i < 28; ++i)
        {
            const int32_t nibble = (block[2 + i / 2] >> ((i & 1) * 4)) & 0xf;
            const int32_t raw = ((nibble >= 8 ? nibble - 16 : nibble) * 4096) >> shift;
            const int32_t value = std::clamp(raw + ((h1 * c1 + h2 * c2 + 32) >> 6), -32768, 32767);
            clip->pcm.push_back(static_cast<int16_t>(value));
            h2 = h1;
            h1 = value;
        }
        if ((flags & 1u) != 0)
        {
            g_endFlags = flags;
            break;
        }
    }
    // The effect's own loop address, when the game has one inside the sample.
    if (ef.dwLoop != 0 && ef.dwLoopAddr > ef.dwAddr && static_cast<uint32_t>(ef.dwLoopAddr - ef.dwAddr) < size)
        clip->loopStart = static_cast<int>(static_cast<uint32_t>(ef.dwLoopAddr - ef.dwAddr) / 16u * 28u);
    g_clips.emplace(address, clip);
    return clip;
}

void writeWav(const std::string &path, const std::vector<int16_t> &pcm, uint32_t rate)
{
    std::FILE *f = std::fopen(path.c_str(), "wb");
    if (!f)
        return;
    const uint32_t bytes = static_cast<uint32_t>(pcm.size() * 2u), riff = 36u + bytes, fmtSize = 16u, byteRate = rate * 2u;
    const uint16_t format = 1, channels = 1, align = 2, bits = 16;
    std::fwrite("RIFF", 1, 4, f);
    std::fwrite(&riff, 4, 1, f);
    std::fwrite("WAVEfmt ", 1, 8, f);
    std::fwrite(&fmtSize, 4, 1, f);
    std::fwrite(&format, 2, 1, f);
    std::fwrite(&channels, 2, 1, f);
    std::fwrite(&rate, 4, 1, f);
    std::fwrite(&byteRate, 4, 1, f);
    std::fwrite(&align, 2, 1, f);
    std::fwrite(&bits, 2, 1, f);
    std::fwrite("data", 1, 4, f);
    std::fwrite(&bytes, 4, 1, f);
    std::fwrite(pcm.data(), 2, pcm.size(), f);
    std::fclose(f);
}

void dumpAll()
{
    int written = 0;
    for (int n = 0; n < kEffects; ++n)
    {
        const EffectStruct &ef = effect(n);
        if (ef.dwSize <= 0)
            continue;
        const ps2_steamhap::ClipRef clip = decode(ef);
        if (!clip)
            continue;
        char name[64];
        std::snprintf(name, sizeof(name), "\\sfx_%02x.wav", n);
        const uint32_t rate = static_cast<uint32_t>(ef.dwMulti * kPitchHz + 0.5);
        writeWav(std::string(dumpDir()) + name, clip->pcm, rate);
g_clips.erase(static_cast<uint32_t>(ef.dwAddr)); // decoded again below, for its end flags
        decode(ef);
        std::fprintf(stderr, "[speaker] effect %02x: address %x size %x rate %u Hz loop %d (from sample %d, end flags %x), %zu samples, %.2f s\n", n,
                     ef.dwAddr, ef.dwSize, rate, ef.dwLoop, clip->loopStart, g_endFlags, clip->pcm.size(),
                     rate ? clip->pcm.size() / static_cast<double>(rate) : 0.0);
        ++written;
    }
    std::fprintf(stderr, "[speaker] %d effects written to %s\n", written, dumpDir());
}

// The human players' cars, as rc_padfx.cpp's race(): the first noHuman of the object list, player n's playerType n-1.
unsigned humanPorts()
{
    const int humans = players::pads();
    return humans <= 0 ? 0u : (1u << std::min(humans, ps2_padfx::kPorts)) - 1u;
}
int carPortAt(uint32_t position)
{
    const mainClass &m = G(mainVarG);
    const sObjectClass &objects = G(objectVarG);
    for (int port = 0; port < ps2_padfx::kPorts && port < players::pads(); ++port)
    {
        const int player = players::playerOf(port);
        const ptr32<_sObject> car = objects.list[player];
        if (!car || car->playerType != players::typeOf(player))
            continue;
        // The car's own position, or one inside its render object (its pos, the usual one).
        const uint32_t object = car.address, rend = car->pRendObj.address;
        if ((position >= object && position < object + sizeof(_sObject)) ||
            (rend && position >= rend && position < rend + sizeof(_sRendObj)))
            return port;
    }
    return -1;
}

double playHz(const PlayStruct &p)
{
    const int32_t product = static_cast<int32_t>(p.wPitch) * p.dwMulti;
    return ((product < 0 ? product + 0xff : product) >> 8) * kPitchHz;
}

bool inRace() { return static_cast<uint32_t>(G(mainVarG).status) == 1u; }

} // namespace

void spuUpload(uint32_t spuAddress, uint32_t guestAddress, uint32_t size)
{
    // Only what lies wholly in the sound chip's RAM and in the game's (the offline tests call with random values).
    guestAddress &= PS2_RAM_MASK;
    if (spuAddress >= kSpuBytes || size == 0 || size > kSpuBytes - spuAddress || size > PS2_RAM_MASK + 1u - guestAddress)
        return;
    const void *data = guest_host(guestAddress);
    if (g_spu.empty())
        g_spu.assign(kSpuBytes, 0);
    std::memcpy(&g_spu[spuAddress], data, size);
    g_clips.clear(); // the playing voices keep their clips
    g_dumpDue = dumpDir() != nullptr;
    if (logOn())
        std::fprintf(stderr, "[speaker] %x bytes of sound data kept for SPU address %x\n", size, spuAddress);
}

void placed(uint32_t position, int camera)
{
    g_position = position;
    g_camera = camera;
}

void played(int playId, int sample)
{
    if (playId < 0 || playId >= kPlays || sample < 0 || sample >= kEffects)
        return;
    Loop &loop = g_loops[playId];
    if (loop.on) // the game uses the play id again: the loop it had is over
    {
        ps2_steamhap::stop(loop.tag, kStopMs);
        loop = Loop{};
    }
    const bool log = logOn();
    const int volume = settings::get().speaker;
    if (!log && (volume <= 0 || !ps2_steamhap::listening(0xfu)))
        return;
    const PlayStruct &p = play(playId);
    const EffectStruct &ef = effect(sample);
    const bool looping = ef.dwLoop != 0, race = inRace();
    unsigned ports = 0;
    const char *why;
    static constexpr const char *kCar[ps2_padfx::kPorts] = {"player 1's car", "player 2's car", "player 3's car", "player 4's car"};
    static constexpr const char *kEngine[ps2_padfx::kPorts] = {"player 1's engine", "player 2's engine", "player 3's engine", "player 4's engine"};
    float gain = kGain;
    if (g_position == 0)
    {
        if (sample >= 0x43 && sample <= 0x46)
            ports = 1u << padfx::menuPort(), why = "menu: the pad that pressed";
        else if (race && !looping)
            ports = humanPorts(), why = "race, no position: every player";
        else
            why = "no position: not played";
    }
    else if (const int port = carPortAt(g_position); port >= 0 && g_camera >= 0 && g_camera != port)
        why = "a player's car from another player's camera: not played";
    else if (port >= 0)
    {
        ports = 1u << port, why = kCar[port];
        if (looping)
        {
            const ptr32<_sObject> car = G(objectVarG).list[port];
            const bool engine = car && car->pDef && sample == *static_cast<int16_t *>(guest_host(car->pDef.address + 0x34u));
            gain = engine ? kEngineGain : kLoopGain;
            if (engine)
            {
                why = kEngine[port];
                if (!engineOn())
                    ports = 0, why = "the engine: off (RC_SPEAKER_ENGINE=0)";
            }
        }
    }
    else
        why = "placed elsewhere: not played";
    const float fullGain = gain; // at the game's full volume: a loop's volume moves with the game's
    gain *= p.bVol / 255.0f;
    const double hz = playHz(p);
    if (log)
        std::fprintf(stderr, "[speaker] play %d: effect %02x vol %d pitch %x flags %x pos %x%s, %.0f Hz -> ports %x (%s)\n", playId,
                     sample, p.bVol, static_cast<uint16_t>(p.wPitch), static_cast<uint16_t>(p.wEffectFlags), g_position,
                     looping ? " loop" : "", hz, ports, why);
    if (ports == 0 || volume <= 0 || !ps2_steamhap::listening(ports))
        return;
    const ps2_steamhap::ClipRef clip = decode(ef);
    if (!clip)
        return;
    const uint32_t tag = (++g_serial << 8) | static_cast<uint32_t>(playId);
    ps2_steamhap::play(ports, clip, hz, gain, tag, looping, why);
    if (looping)
    {
        loop.on = true;
        loop.sample = sample;
        loop.ports = ports;
        loop.tag = tag;
        loop.gain = fullGain;
        loop.clip = clip;
    }
}

void frame(bool)
{
    ps2_steamhap::setVolume(settings::get().speaker);
    if (g_dumpDue && G(sfxVarG).bInitOk)
    {
        g_dumpDue = false;
        dumpAll();
    }
    // The loops: kept while the game's play lives and is the same sound, at the pitch and volume the game gives it
    // now; silent while the game is paused.
    const bool paused = G(mainVarG).pauseMenu != 0;
    for (int id = 0; id < kPlays; ++id)
    {
        Loop &loop = g_loops[id];
        if (!loop.on)
            continue;
        const PlayStruct &p = play(id);
        if ((p.wControlFlags & 1) == 0 || p.bVoice1 < 0)
        {
            ps2_steamhap::stop(loop.tag, kStopMs);
            if (logOn())
                std::fprintf(stderr, "[speaker] play %d: effect %02x's loop ended\n", id, loop.sample);
            loop = Loop{};
            continue;
        }
        ps2_steamhap::keep(loop.tag, playHz(p), paused ? 0.0f : loop.gain * p.bVol / 255.0f);
    }
}

void volumeChanged()
{
    ps2_steamhap::setVolume(settings::get().speaker);
    const unsigned ports = 1u << padfx::menuPort();
    if (!G(sfxVarG).bInitOk || !ps2_steamhap::listening(ports))
        return;
    const EffectStruct &ef = effect(0x45);
    if (const ps2_steamhap::ClipRef clip = decode(ef))
        ps2_steamhap::play(ports, clip, 0x100 * ef.dwMulti / 256 * kPitchHz, kGain * 0.5f, ++g_serial << 8, false,
                           "Controller speaker: the new volume");
}

} // namespace rc::speaker
