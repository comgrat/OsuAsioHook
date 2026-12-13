#pragma once

#include "bass_defs.h"
#include "shared_ipc.h"
#include <atomic>
#include <memory>
#include <vector>
#include <unordered_map>
#include <windows.h>

namespace osuasio {

struct BassApi {
    PFN_BASS_Init Init = nullptr;
    PFN_BASS_Free Free = nullptr;
    PFN_BASS_GetDevice GetDevice = nullptr;
    PFN_BASS_SetDevice SetDevice = nullptr;
    PFN_BASS_GetDeviceInfo GetDeviceInfo = nullptr;
    PFN_BASS_GetInfo GetInfo = nullptr;
    PFN_BASS_SetConfig SetConfig = nullptr;
    PFN_BASS_GetConfig GetConfig = nullptr;
    PFN_BASS_ErrorGetCode ErrorGetCode = nullptr;
    PFN_BASS_Start Start = nullptr;
    PFN_BASS_Stop Stop = nullptr;
    PFN_BASS_Pause Pause = nullptr;
    PFN_BASS_IsStarted IsStarted = nullptr;
    PFN_BASS_GetVolume GetVolume = nullptr;
    PFN_BASS_SetVolume SetVolume = nullptr;

    PFN_BASS_StreamCreate StreamCreate = nullptr;
    PFN_BASS_StreamCreateFile StreamCreateFile = nullptr;
    PFN_BASS_StreamCreateFileUser StreamCreateFileUser = nullptr;
    PFN_BASS_StreamFree StreamFree = nullptr;

    PFN_BASS_SampleLoad SampleLoad = nullptr;
    PFN_BASS_SampleCreate SampleCreate = nullptr;
    PFN_BASS_SampleSetData SampleSetData = nullptr;
    PFN_BASS_SampleGetData SampleGetData = nullptr;
    PFN_BASS_SampleGetInfo SampleGetInfo = nullptr;
    PFN_BASS_SampleSetInfo SampleSetInfo = nullptr;
    PFN_BASS_SampleFree SampleFree = nullptr;
    PFN_BASS_SampleGetChannel SampleGetChannel = nullptr;
    PFN_BASS_SampleStop SampleStop = nullptr;

    PFN_BASS_ChannelPlay ChannelPlay = nullptr;
    PFN_BASS_ChannelPause ChannelPause = nullptr;
    PFN_BASS_ChannelStop ChannelStop = nullptr;
    PFN_BASS_ChannelIsActive ChannelIsActive = nullptr;
    PFN_BASS_ChannelGetPosition ChannelGetPosition = nullptr;
    PFN_BASS_ChannelSetPosition ChannelSetPosition = nullptr;
    PFN_BASS_ChannelGetLength ChannelGetLength = nullptr;
    PFN_BASS_ChannelBytes2Seconds ChannelBytes2Seconds = nullptr;
    PFN_BASS_ChannelSeconds2Bytes ChannelSeconds2Bytes = nullptr;
    PFN_BASS_ChannelSetAttribute ChannelSetAttribute = nullptr;
    PFN_BASS_ChannelGetAttribute ChannelGetAttribute = nullptr;
    PFN_BASS_ChannelSlideAttribute ChannelSlideAttribute = nullptr;
    PFN_BASS_ChannelIsSliding ChannelIsSliding = nullptr;
    PFN_BASS_ChannelGetData ChannelGetData = nullptr;
    PFN_BASS_ChannelGetLevel ChannelGetLevel = nullptr;
    PFN_BASS_ChannelGetLevelEx ChannelGetLevelEx = nullptr;
    PFN_BASS_ChannelGetInfo ChannelGetInfo = nullptr;
    PFN_BASS_ChannelFlags ChannelFlags = nullptr;
    PFN_BASS_ChannelSetDevice ChannelSetDevice = nullptr;
    PFN_BASS_ChannelGetDevice ChannelGetDevice = nullptr;

    PFN_BASS_FX_TempoCreate FX_TempoCreate = nullptr;
    PFN_BASS_FX_ReverseCreate FX_ReverseCreate = nullptr;
    PFN_BASS_FX_TempoGetRateRatio FX_TempoGetRateRatio = nullptr;
    PFN_BASS_FX_TempoGetSource FX_TempoGetSource = nullptr;
};

// Re-entrancy guard: whenever our hook/decoder calls real BASS functions,
// increment tls_internalBassDepth so hooks pass straight through to trampolines.
extern thread_local int tls_internalBassDepth;

struct ScopedInternalBassCall {
    ScopedInternalBassCall() { ++tls_internalBassDepth; }
    ~ScopedInternalBassCall() { --tls_internalBassDepth; }
};

struct MixerRuntimeSettings {
    std::atomic<float> masterVolume{1.0f};
    std::atomic<float> musicVolumeTrim{1.0f};
    std::atomic<float> hitsoundVolumeTrim{1.0f};
    std::atomic<float> latencyCompensationMs{0.0f};
    std::atomic<bool> autoCompensateLatency{true};
    std::atomic<bool> enableSoftLimiter{true};
    std::atomic<int> resamplerQuality{1}; // 0=linear, 1=cubic Hermite
    std::atomic<float> bassGlobalVolume{1.0f};
    std::atomic<float> bassGVolSample{1.0f};
    std::atomic<float> bassGVolStream{1.0f};
};

struct MixerTelemetry {
    float peakL = 0.0f;
    float peakR = 0.0f;
    float musicPeakL = 0.0f;
    float musicPeakR = 0.0f;
    float sfxPeakL = 0.0f;
    float sfxPeakR = 0.0f;
    int32_t activeSampleVoices = 0;
    int32_t loadedSampleCount = 0;
    int32_t activeMusicStreams = 0;
    int32_t musicPlaying = 0;
    double musicPositionMs = 0.0;
    double musicLengthMs = 0.0;
    float musicRateRatio = 1.0f;
    float musicEffectiveFreq = 44100.0f;
};

struct SampleAsset {
    HSAMPLE hSample = 0;
    DWORD origFreq = 44100;
    DWORD origChans = 2;
    DWORD origLengthBytes = 0;
    DWORD origRes = 16;
    DWORD flags = 0;
    DWORD maxPolyphony = 8;
    float defaultVol = 1.0f;
    float defaultPan = 0.0f;
    size_t numFrames = 0;
    bool isSilent = false;
    // Padded stereo float32 buffers: length = numFrames + 4; real audio at [2 .. numFrames + 1]
    std::vector<float> pcmL;
    std::vector<float> pcmR;
};

class MixerEngine {
public:
    static constexpr uint32_t VIRTUAL_HANDLE_TAG  = 0x40000000u;
    static constexpr uint32_t VIRTUAL_HANDLE_MASK = 0xF0000000u;
    static constexpr size_t MAX_SAMPLE_VOICES = 256;
    static constexpr size_t MAX_MUSIC_STREAMS = 16;

    MixerEngine();
    ~MixerEngine();

    void SetBassApi(const BassApi* api) { bass_ = api; }
    void StartThreads();
    void StopThreads();
    void FastShutdownOnProcessExit();
    void ResetAllAudio(); // Called on BASS_Free

    // Real-time audio callback (lock-free, allocation-free)
    void Render(float* outL, float* outR, long frames, double sampleRate, int64_t qpcTimestamp, long outputLatencySamples);

    // Trigger short pleasant test chime from UI
    void TriggerTestTone();

    // --- Sample Asset & Virtual Sample Channel Management ---
    static bool IsVirtualSampleChannel(DWORD handle) {
        return (handle & VIRTUAL_HANDLE_MASK) == VIRTUAL_HANDLE_TAG && (handle & 0xFFFu) > 0 && (handle & 0xFFFu) <= MAX_SAMPLE_VOICES;
    }

    void RegisterOrUpdateSample(HSAMPLE hSample);
    void UnregisterSample(HSAMPLE hSample);
    void StopSampleVoices(HSAMPLE hSample);
    HCHANNEL AcquireSampleChannel(HSAMPLE hSample, BOOL onlynew);
    bool HasSampleChannel(HCHANNEL ch) { return LookupVoice(ch) != nullptr; }

    BOOL SampleChannelPlay(HCHANNEL ch, BOOL restart);
    BOOL SampleChannelPause(HCHANNEL ch);
    BOOL SampleChannelStop(HCHANNEL ch);
    DWORD SampleChannelIsActive(HCHANNEL ch);
    BOOL SampleChannelSetAttribute(HCHANNEL ch, DWORD attrib, float value);
    BOOL SampleChannelGetAttribute(HCHANNEL ch, DWORD attrib, float* value);
    BOOL SampleChannelSlideAttribute(HCHANNEL ch, DWORD attrib, float value, DWORD timeMs);
    BOOL SampleChannelIsSliding(HCHANNEL ch, DWORD attrib);
    QWORD SampleChannelGetLength(HCHANNEL ch, DWORD mode);
    QWORD SampleChannelGetPosition(HCHANNEL ch, DWORD mode);
    BOOL SampleChannelSetPosition(HCHANNEL ch, QWORD pos, DWORD mode);
    double SampleChannelBytes2Seconds(HCHANNEL ch, QWORD pos);
    QWORD SampleChannelSeconds2Bytes(HCHANNEL ch, double pos);
    BOOL SampleChannelGetInfo(HCHANNEL ch, BASS_CHANNELINFO* info);
    DWORD SampleChannelFlags(HCHANNEL ch, DWORD flags, DWORD mask);

    // --- Music / Managed Decode Stream Management ---
    bool RegisterMusicStream(HSTREAM realHandle, DWORD originalUserFlags, bool isTempo, bool isReverse, HSTREAM sourceDecodeHandle);
    bool IsManagedStream(DWORD handle);
    void UnregisterMusicStream(HSTREAM realHandle);

    BOOL StreamPlay(HSTREAM h, BOOL restart);
    BOOL StreamPause(HSTREAM h);
    BOOL StreamStop(HSTREAM h);
    DWORD StreamIsActive(HSTREAM h);
    QWORD StreamGetPosition(HSTREAM h, DWORD mode);
    BOOL StreamSetPosition(HSTREAM h, QWORD pos, DWORD mode);
    BOOL StreamSetAttribute(HSTREAM h, DWORD attrib, float value);
    BOOL StreamGetAttribute(HSTREAM h, DWORD attrib, float* value);
    BOOL StreamSlideAttribute(HSTREAM h, DWORD attrib, float value, DWORD timeMs);
    BOOL StreamIsSliding(HSTREAM h, DWORD attrib);
    BOOL StreamGetInfo(HSTREAM h, BASS_CHANNELINFO* info);
    DWORD StreamFlags(HSTREAM h, DWORD flags, DWORD mask);
    DWORD StreamGetLevel(HSTREAM h);
    BOOL StreamGetLevelEx(HSTREAM h, float* levels, float lengthSec, DWORD flags);
    DWORD StreamGetData(HSTREAM h, void* buffer, DWORD length);

    // Global pause/stop/start (BASS_Pause / BASS_Start / BASS_Stop)
    void SetGlobalPaused(bool paused);
    void StopAllChannels();
    bool IsGlobalPaused() const { return globalPaused_.load(std::memory_order_acquire); }

    MixerRuntimeSettings& Settings() { return settings_; }
    MixerTelemetry GetTelemetry();

private:
    friend struct MixerClockFixture;
    struct SampleVoice {
        std::atomic<uint32_t> handle{0};
        std::atomic<uint32_t> state{BASS_ACTIVE_STOPPED}; // STOPPED=0, PLAYING=1, PAUSED=3
        std::atomic<const SampleAsset*> asset{nullptr};
        std::atomic<HSAMPLE> ownerSample{0};

        std::atomic<float> volume{1.0f};
        std::atomic<float> pan{0.0f};
        std::atomic<float> freq{44100.0f};
        std::atomic<int> noRamp{0};
        std::atomic<bool> loop{false};
        std::atomic<uint32_t> resetPosFlag{0};
        std::atomic<double> pendingSeekFrame{-1.0};

        // Slide attribute (volume/pan/freq)
        std::atomic<bool> slidingVol{false};
        std::atomic<float> slideVolTarget{1.0f};
        std::atomic<float> slideVolStepPerSec{0.0f};

        // Owned strictly by RT audio thread (or reset under voiceCs_ when stopped)
        double posFrame = 0.0;
        float curGainL = 0.0f;
        float curGainR = 0.0f;
        float fadeOutGain = 0.0f;
        float lastOutL = 0.0f;
        float lastOutR = 0.0f;
        uint32_t lastStateSeen = BASS_ACTIVE_STOPPED;
        uint64_t startOrder = 0;
        // Cached bytes/frame for position queries
        std::atomic<uint64_t> approxFramePos{0};
    };

    static constexpr size_t RING_FRAMES = 8192;
    static constexpr size_t RING_MASK = RING_FRAMES - 1;
    static constexpr size_t TAP_FRAMES = 32768;
    static constexpr size_t TAP_MASK = TAP_FRAMES - 1;

    struct ClockSnapshot {
        std::atomic<uint32_t> seq{0}; // even = stable, odd = writing
        std::atomic<double> bytePos{0.0}; // Latency-compensated position at buffer start
        std::atomic<double> durationSec{0.0};
        std::atomic<int64_t> qpcTimestamp{0};
        std::atomic<double> bytesPerSec{176400.0};
        std::atomic<bool> valid{false};
    };

    struct MusicStream {
        std::atomic<bool> inUse{false};
        std::atomic<HSTREAM> handle{0};
        HSTREAM sourceHandle = 0;
        DWORD userFlags = 0;
        bool isTempo = false;
        bool isReverse = false;

        DWORD origFreq = 44100;
        DWORD origChans = 2;
        DWORD sampleFlags = 0;
        double origBytesPerFrame = 4.0;
        QWORD lengthBytes = 0;

        std::atomic<uint32_t> state{BASS_ACTIVE_STOPPED};
        std::atomic<float> volume{1.0f};
        std::atomic<float> pan{0.0f};
        std::atomic<float> freq{44100.0f};
        std::atomic<float> tempoRatio{1.0f};
        std::atomic<float> reverseDir{1.0f};
        std::atomic<int> noRamp{0};
        std::atomic<bool> loop{false};

        // Volume slide
        std::atomic<bool> slidingVol{false};
        std::atomic<float> slideVolTarget{1.0f};
        std::atomic<float> slideVolStepPerSec{0.0f};

        // Generation-synchronized SPSC ring buffer (Decoder -> RT Audio)
        SRWLOCK renderGate = SRWLOCK_INIT;
        CRITICAL_SECTION decodeCs{};
        bool decodeCsInit = false;
        std::atomic<uint32_t> seekGen{1};
        std::atomic<uint32_t> activeGen{1};
        std::atomic<uint64_t> writeIdx{0};
        std::atomic<uint64_t> readIdx{0};
        std::atomic<uint64_t> loopBufferedUntil{0};
        std::atomic<bool> eofReached{false};
        // Current audible cursor, including when a snapshot is mid-publication.
        std::atomic<uint64_t> playbackBytePos{0};

        // Ring buffers (allocated once on slot activation / reused)
        std::vector<float> ringL;
        std::vector<float> ringR;
        std::vector<uint64_t> ringBytePos;

        // Non-destructive visualizer tap (written by RT audio, read by GetLevel/GetData FFT)
        std::unique_ptr<std::atomic<float>[]> tapL;
        std::unique_ptr<std::atomic<float>[]> tapR;
        std::atomic<uint64_t> tapWriteIdx{0};
        std::atomic<double> tapSampleRate{44100.0};

        // Sub-ms interpolated clock snapshot (written by RT audio, read by GetPosition)
        ClockSnapshot clock{};

        // RT-audio-thread-only interpolation state
        double fracPos = 0.0;
        double rtBlockEnd = 0.0;
        uint64_t rtBlockStart = 0;
        float curGainL = 0.0f;
        float curGainR = 0.0f;
        float fadeOutGain = 0.0f;
        float lastOutL = 0.0f;
        float lastOutR = 0.0f;
        uint32_t rtLastGen = 0;
        uint32_t rtLastState = BASS_ACTIVE_STOPPED;
    };

    struct RetiredAsset {
        std::shared_ptr<SampleAsset> asset;
        uint64_t retireEpoch = 0;
    };

    static DWORD WINAPI DecoderThreadProc(LPVOID param);
    void RunDecoderLoop();
    bool PrefillStreamLocked(MusicStream& ms, size_t maxFramesToDecode);
    static QWORD UpdateCursor(MusicStream& ms, QWORD previous, double bytes, bool forward);
    QWORD ReadClock(MusicStream& ms);
    void FreezeClock(MusicStream& ms);
    void ReclaimRetiredAssets();

    SampleVoice* LookupVoice(HCHANNEL ch);
    MusicStream* LookupStream(HSTREAM h);
    void MixSampleVoices(float* sfxL, float* sfxR, long frames, double sampleRate, int resamplerQuality, int32_t& outActiveCount);
    void MixMusicStreams(float* musL, float* musR, long frames, double sampleRate, int64_t qpcTimestamp, double latencySec, int resamplerQuality, int32_t& outActiveCount);

    const BassApi* bass_ = nullptr;
    MixerRuntimeSettings settings_{};

    SampleVoice voices_[MAX_SAMPLE_VOICES];
    MusicStream streams_[MAX_MUSIC_STREAMS];

    CRITICAL_SECTION assetCs_{};
    CRITICAL_SECTION voiceAllocCs_{};
    CRITICAL_SECTION streamTableCs_{};
    SRWLOCK playbackGate_ = SRWLOCK_INIT;

    std::unordered_map<HSAMPLE, std::shared_ptr<SampleAsset>> assets_;
    std::vector<RetiredAsset> retiredAssets_;
    uint32_t voiceGenCounter_ = 1;
    uint64_t voiceStartSeq_ = 1;

    HANDLE decoderThread_ = nullptr;
    HANDLE wakeDecoderEvent_ = nullptr;
    std::atomic<bool> decoderWakePending_{false};
    std::atomic<bool> stopThreads_{false};
    bool processExiting_ = false;
    bool timerPeriodSet_ = false;
    std::atomic<bool> globalPaused_{false};

    std::atomic<uint64_t> renderEpoch_{0};
    double qpcInvFreq_ = 0.0;

    // Test tone state (RT thread only except trigger atomic)
    std::atomic<uint32_t> testToneTrigger_{0};
    uint32_t testToneSeen_ = 0;
    double testTonePhase_ = 0.0;
    double testToneTime_ = 10.0;

    // Scratch buffers for RT thread (pre-allocated to avoid any allocation in Render)
    std::vector<float> scratchMusL_;
    std::vector<float> scratchMusR_;
    std::vector<float> scratchSfxL_;
    std::vector<float> scratchSfxR_;

    // Live telemetry atomics
    std::atomic<float> peakL_{0.0f};
    std::atomic<float> peakR_{0.0f};
    std::atomic<float> musicPeakL_{0.0f};
    std::atomic<float> musicPeakR_{0.0f};
    std::atomic<float> sfxPeakL_{0.0f};
    std::atomic<float> sfxPeakR_{0.0f};
    std::atomic<int32_t> activeVoicesCount_{0};
    std::atomic<int32_t> activeStreamsCount_{0};
};

} // namespace osuasio
