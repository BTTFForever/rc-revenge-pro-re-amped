#include "ps2x/iop/audio_trace.h"
#include "ps2x/iop/host_sound.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace ps2x::iop
{
    AudioTrace *g_audioTrace = AudioTrace::open();
    uint32_t g_audioWitnessPc = g_audioTrace ? 0x47220u : ~0u;
    HostSound *g_hostSound = nullptr;
    bool g_spu2Silent = false;

    namespace
    {
        std::FILE *file(void *handle) { return static_cast<std::FILE *>(handle); }

        template <typename T>
        void put(uint8_t *&out, T value)
        {
            std::memcpy(out, &value, sizeof(T));
            out += sizeof(T);
        }

        // RPC buffers are small (sdrdrv 64 bytes, MUSICIRX a word); a cap keeps a stray size from filling the file.
        constexpr size_t kRpcBytesMax = 4096u;
    }

    AudioTrace *AudioTrace::open()
    {
        const char *path = std::getenv("RC_AUDIO_TRACE");
        if (!path || !*path)
        {
            // The shadow checks alone: the hooks feed their tap, nothing is written.
            const auto set = [](const char *name) {
                const char *value = std::getenv(name);
                return value && *value && *value != '0';
            };
            if (!set("RC_AUDIO_SHADOW") && !set("RC_MUSIC_SHADOW"))
                return nullptr;
            auto *trace = new AudioTrace();
            trace->m_lastFrameNs = nowNs();
            return trace;
        }
        std::FILE *out = std::fopen(path, "wb");
        if (!out)
        {
            std::fprintf(stderr, "[audiotrace] cannot write %s\n", path);
            return nullptr;
        }
        std::setvbuf(out, nullptr, _IOFBF, 1u << 20);
        auto *trace = new AudioTrace();
        trace->m_file = out;
        const char *pcm = std::getenv("RC_AUDIO_TRACE_PCM");
        if (pcm && *pcm && *pcm != '0')
        {
            const std::string pcmPath = std::string(path) + ".pcm";
            trace->m_pcm = std::fopen(pcmPath.c_str(), "wb");
            if (trace->m_pcm)
                std::setvbuf(file(trace->m_pcm), nullptr, _IOFBF, 1u << 20);
        }
        uint8_t header[64]{};
        std::memcpy(header, "RCAUDTR1", 8u);
        uint8_t *p = header + 8;
        put<uint32_t>(p, kVersion);
        put<uint32_t>(p, sizeof(header));
        put<uint32_t>(p, 48000u);
        put<uint32_t>(p, static_cast<uint32_t>(kCyclesPerSample));
        put<uint64_t>(p, nowNs());
        std::fwrite(header, 1u, sizeof(header), out);
        trace->m_bytes = sizeof(header);
        trace->m_lastFrameNs = nowNs();
        std::fprintf(stderr, "[audiotrace] writing %s%s\n", path, trace->m_pcm ? " (and .pcm)" : "");
        std::atexit([] {
            if (g_audioTrace)
                g_audioTrace->close();
        });
        return trace;
    }

    void AudioTrace::record(uint8_t type, const void *head, size_t headBytes, const void *tail, size_t tailBytes)
    {
        if (!m_file)
            return;
        if (type != kRecSpuPio && m_pioCount != 0u)
            flushPio();
        const uint32_t payload = static_cast<uint32_t>(headBytes + tailBytes);
        uint8_t prefix[8]{type, 0u, 0u, 0u};
        std::memcpy(prefix + 4, &payload, 4u);
        std::fwrite(prefix, 1u, sizeof(prefix), file(m_file));
        if (headBytes)
            std::fwrite(head, 1u, headBytes, file(m_file));
        if (tailBytes)
            std::fwrite(tail, 1u, tailBytes, file(m_file));
        m_bytes += sizeof(prefix) + payload;
    }

    void AudioTrace::flushPio()
    {
        const uint32_t count = m_pioCount;
        m_pioCount = 0u;
        uint8_t head[16];
        uint8_t *p = head;
        put<uint64_t>(p, m_pioSample);
        put<uint32_t>(p, m_pioCore);
        put<uint32_t>(p, m_pioStart);
        record(kRecSpuPio, head, sizeof(head), m_pioData, count * sizeof(uint16_t));
    }

    void AudioTrace::spuReset(uint64_t cycle, const int16_t *pending, size_t frames)
    {
        if (m_tap)
            m_tap->spuReset();
        spuPcm(pending, frames);
        m_sampleBase += cycle / kCyclesPerSample;
        m_spuCycle = 0u;
        uint8_t head[8];
        uint8_t *p = head;
        put<uint64_t>(p, m_sampleBase);
        record(kRecSpuReset, head, sizeof(head));
    }

    void AudioTrace::spuWrite(uint64_t cycle, uint32_t offset, uint16_t value)
    {
        if (m_tap)
            m_tap->spuWrite(offset, value);
        uint8_t head[12];
        uint8_t *p = head;
        put<uint64_t>(p, sample(cycle));
        put<uint16_t>(p, static_cast<uint16_t>(offset));
        put<uint16_t>(p, value);
        record(kRecSpuWrite, head, sizeof(head));
    }

    void AudioTrace::spuPio(uint64_t cycle, uint32_t core, uint32_t address, uint16_t value)
    {
        if (m_tap)
            m_tap->spuWrite(core * 0x400u + 0x1ACu, value);
        if (!m_file)
            return;
        const uint64_t now = sample(cycle);
        if (m_pioCount != 0u &&
            (now != m_pioSample || core != m_pioCore || address != m_pioNext || m_pioCount == std::size(m_pioData)))
            flushPio();
        if (m_pioCount == 0u)
        {
            m_pioSample = now;
            m_pioCore = core;
            m_pioStart = address;
        }
        m_pioData[m_pioCount++] = value;
        m_pioNext = (address + 1u) & 0xFFFFFu;
    }

    void AudioTrace::spuDmaStart(uint64_t cycle, uint32_t core, bool autoDma)
    {
        if (m_tap)
            m_tap->spuDmaStart(core);
        uint8_t head[16];
        uint8_t *p = head;
        put<uint64_t>(p, sample(cycle));
        put<uint32_t>(p, core);
        put<uint32_t>(p, autoDma ? 1u : 0u);
        record(kRecSpuDmaStart, head, sizeof(head));
    }

    void AudioTrace::spuDma(uint64_t cycle, uint32_t core, bool toSpu, uint32_t address, const uint8_t *data, size_t bytes)
    {
        if (m_tap)
            m_tap->spuDma(core, toSpu, data, bytes);
        uint8_t head[24];
        uint8_t *p = head;
        put<uint64_t>(p, sample(cycle));
        put<uint32_t>(p, core);
        put<uint32_t>(p, toSpu ? 1u : 0u);
        put<uint32_t>(p, address);
        put<uint32_t>(p, static_cast<uint32_t>(bytes));
        record(kRecSpuDma, head, sizeof(head), toSpu ? data : nullptr, toSpu ? bytes : 0u);
    }

    void AudioTrace::spuIrq(uint64_t cycle, uint16_t irqInfo)
    {
        uint8_t head[12];
        uint8_t *p = head;
        put<uint64_t>(p, sample(cycle));
        put<uint16_t>(p, irqInfo);
        put<uint16_t>(p, 0u);
        record(kRecSpuIrq, head, sizeof(head));
    }

    void AudioTrace::spuPcm(const int16_t *samples, size_t frames)
    {
        if (!m_pcm || frames == 0u)
            return;
        std::fwrite(samples, sizeof(int16_t) * 2u, frames, file(m_pcm));
        m_pcmFrames += frames;
    }

    uint32_t AudioTrace::rpcCall(uint64_t eeCycle, uint32_t sid, uint32_t function, uint32_t mode, uint32_t sendAddr,
                                 uint32_t sendSize, uint32_t recvAddr, uint32_t recvSize, const uint8_t *send,
                                 size_t sendBytes)
    {
        if (m_tap)
            m_tap->rpcCall(sid, function, send, sendBytes);
        const uint32_t seq = ++m_seq;
        uint8_t head[52];
        uint8_t *p = head;
        put<uint32_t>(p, seq);
        put<uint32_t>(p, m_frame);
        put<uint64_t>(p, eeCycle);
        put<uint64_t>(p, sample(m_spuCycle));
        put<uint32_t>(p, sid);
        put<uint32_t>(p, function);
        put<uint32_t>(p, mode);
        put<uint32_t>(p, sendAddr);
        put<uint32_t>(p, sendSize);
        put<uint32_t>(p, recvAddr);
        put<uint32_t>(p, recvSize);
        record(kRecRpcCall, head, sizeof(head), send, std::min(sendBytes, kRpcBytesMax));
        return seq;
    }

    void AudioTrace::rpcReply(uint32_t seq, uint64_t eeCycle, uint32_t sid, uint32_t function, bool handled,
                              uint32_t recvSize, uint64_t hostNs, const uint8_t *recv, size_t recvBytes)
    {
        uint8_t head[48];
        uint8_t *p = head;
        put<uint32_t>(p, seq);
        put<uint32_t>(p, m_frame);
        put<uint64_t>(p, eeCycle);
        put<uint64_t>(p, sample(m_spuCycle));
        put<uint32_t>(p, sid);
        put<uint32_t>(p, function);
        put<uint32_t>(p, handled ? 1u : 0u);
        put<uint32_t>(p, recvSize);
        put<uint64_t>(p, hostNs);
        record(kRecRpcReply, head, sizeof(head), recv, std::min(recvBytes, kRpcBytesMax));
        if (m_tap)
            m_tap->rpcReply(sid, function, recv, recvBytes);
        m_rpcNs += hostNs;
        ++m_soundRpcs;
    }

    void AudioTrace::rpcMemory(uint32_t address, uint32_t bytes)
    {
        if (!m_file || bytes == 0u || bytes > 0x10000u)
            return;
        std::vector<uint8_t> data(bytes);
        if (!readIop(address, data.data(), bytes))
            return;
        uint8_t head[16];
        uint8_t *p = head;
        put<uint64_t>(p, sample(m_spuCycle));
        put<uint32_t>(p, address);
        put<uint32_t>(p, bytes);
        record(kRecIopMem, head, sizeof(head), data.data(), bytes);
    }

    void AudioTrace::frame(uint32_t gameFrame, uint64_t eeCycle)
    {
        if (m_tap)
            m_tap->frame(gameFrame);
        const uint64_t now = nowNs();
        const uint64_t hostNs = now - m_lastFrameNs;
        m_lastFrameNs = now;
        m_frame = gameFrame;
        uint8_t head[60];
        uint8_t *p = head;
        put<uint32_t>(p, gameFrame);
        put<uint64_t>(p, eeCycle);
        put<uint64_t>(p, sample(m_spuCycle));
        put<uint64_t>(p, hostNs);
        put<uint64_t>(p, m_iopNs);
        put<uint64_t>(p, m_spuNs);
        put<uint64_t>(p, m_rpcNs);
        put<uint32_t>(p, m_soundRpcs);
        record(kRecFrame, head, sizeof(head));
        ++m_sumFrames;
        m_sumHostNs += hostNs;
        m_sumIopNs += m_iopNs;
        m_sumSpuNs += m_spuNs;
        m_sumRpcNs += m_rpcNs;
        m_sumRpcs += m_soundRpcs;
        m_iopNs = m_spuNs = m_rpcNs = 0u;
        m_soundRpcs = 0u;
        // A line every 600 frames, and the file kept current for a run that ends without exit handlers.
        if (!m_file) // the shadow check alone: no file, no totals line
        {
            m_sumFrames = m_sumHostNs = m_sumIopNs = m_sumSpuNs = m_sumRpcNs = m_sumRpcs = 0u;
            return;
        }
        if ((gameFrame % 60u) == 0u)
        {
            std::fflush(file(m_file));
            if (m_pcm)
                std::fflush(file(m_pcm));
        }
        if (m_sumFrames == 600u)
        {
            const double frames = static_cast<double>(m_sumFrames);
            std::fprintf(stderr,
                         "[audiotrace] frame %u: %.2f ms a frame, IOP %.3f ms (SPU2 render %.3f), sound RPCs %.1f a frame "
                         "taking %.3f ms; %.1f MB written\n",
                         gameFrame, m_sumHostNs / frames / 1e6, m_sumIopNs / frames / 1e6, m_sumSpuNs / frames / 1e6,
                         m_sumRpcs / frames, m_sumRpcNs / frames / 1e6, m_bytes / 1048576.0);
            m_sumFrames = m_sumHostNs = m_sumIopNs = m_sumSpuNs = m_sumRpcNs = m_sumRpcs = 0u;
        }
    }

    void AudioTrace::text(const char *label)
    {
        uint8_t head[8];
        uint8_t *p = head;
        put<uint64_t>(p, sample(m_spuCycle));
        record(kRecText, head, sizeof(head), label, std::strlen(label));
    }

    void AudioTrace::witness(const char *line)
    {
        if (m_tap)
            m_tap->witness(line);
        if (!m_file)
            return;
        const std::string text = std::string("irx ") + line;
        uint8_t head[8];
        uint8_t *p = head;
        put<uint64_t>(p, sample(m_spuCycle));
        record(kRecText, head, sizeof(head), text.data(), text.size());
    }

    void AudioTrace::close()
    {
        if (m_pioCount != 0u)
            flushPio();
        if (m_file)
        {
            std::fclose(file(m_file));
            m_file = nullptr;
        }
        if (m_pcm)
        {
            std::fclose(file(m_pcm));
            m_pcm = nullptr;
        }
    }
}
