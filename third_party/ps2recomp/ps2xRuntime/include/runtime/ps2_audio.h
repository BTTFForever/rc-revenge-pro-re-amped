#ifndef PS2_AUDIO_H
#define PS2_AUDIO_H

#include <cstdint>
#include <memory>
#include <mutex>
#include <span>
#include <unordered_map>
#include <vector>

class PS2AudioBackend
{
public:
    PS2AudioBackend();
    ~PS2AudioBackend();

    void onVagTransfer(const uint8_t *rdram, uint32_t srcAddr, uint32_t sizeBytes);
    void onVagTransferFromBuffer(const uint8_t *data, uint32_t sizeBytes, uint32_t keyAddr);
    void onSoundCommand(uint32_t sid, uint32_t rpcNum,
                        const uint8_t *sendBuf, uint32_t sendSize,
                        uint8_t *recvBuf, uint32_t recvSize);

    void play(uint32_t sampleAddr, float pitch = 1.0f, float volume = 1.0f,
              uint32_t voiceIndex = 0xFFFFFFFFu);
    void stop(uint32_t voiceId);
    void stopAll();
    void setAudioReady(bool ready);
    void submitPcm(std::span<const int16_t> samples);
    void resetPcm();
    // RC: the output buffer's size. Normal waits for about 43 ms of sound before playing (and after a dropout);
    // low latency for much less, and trims any build-up back to it. Applies at once.
    static void setLowLatency(bool on);
    static bool lowLatency();
    // RC: another output plays the game's sound (the native sound path, ps2x/iop/host_sound.h). Set before the
    // runtime initialises: then no audio device or stream is opened here and submitted PCM is dropped.
    static void setHostOutput(bool on);
    static bool hostOutput();
    // RC: the latency mark (RC_AUDIO_MARK, a test aid): the game is about to key on mark `number`, the only sound of
    // the run. Logs when its first sample reaches the ring (submitPcm) and when it leaves for the output stream.
    static void armMark(int number);

private:
    struct DecodedSample
    {
        std::vector<int16_t> pcm;
        uint32_t sampleRate = 44100;
    };

    struct Impl;
    std::unique_ptr<Impl> m_impl;
    bool m_audioReady = false;
    uint32_t m_mostRecentSampleKey = 0;
    std::vector<DecodedSample> m_loadOrderSamples;
    std::vector<uint32_t> m_loadOrderSampleKeys;
    std::unordered_map<uint32_t, DecodedSample> m_sampleBank;
    std::mutex m_mutex;

    void playDecodedSample(uint32_t sampleKey, DecodedSample &sample, float pitch, float volume,
                          bool isBgm = false);
    void pruneFinishedSounds();
};

#endif
