#pragma once

#include <stdint.h>

static constexpr uint32_t OSU_ASIO_IPC_MAGIC = 0x4F534148u; // "OSAH"
static constexpr uint32_t OSU_ASIO_IPC_VERSION = 2u;

static constexpr const wchar_t* OSU_ASIO_SHM_NAME = L"Local\\OsuAsioBridge_SharedState_V2";
static constexpr const wchar_t* OSU_ASIO_CMD_EVENT = L"Local\\OsuAsioBridge_CmdEvent_V2";

// Command flags from UI -> Hook
static constexpr uint32_t CMD_OPEN_CONTROL_PANEL = 1u << 0;
static constexpr uint32_t CMD_REINIT_ASIO        = 1u << 1;
static constexpr uint32_t CMD_RESET_XRUNS        = 1u << 2;
static constexpr uint32_t CMD_PLAY_TEST_TONE     = 1u << 3;

#pragma pack(push, 8)
struct OsuAsioSharedState {
    uint32_t magic;
    uint32_t version;

    // --- Live Configuration (written by UI or loaded from config.ini) ---
    volatile uint32_t configSeq;
    volatile uint32_t commandFlags;

    char driverName[128];            // Desired ASIO driver name (empty = auto)
    int32_t preferredSampleRate;     // 0 = keep driver default
    int32_t preferredBufferSize;     // 0 = keep driver preferred
    float masterVolume;              // 0.0 .. 2.0 (default 1.0)
    float musicVolumeTrim;           // 0.0 .. 2.0 (default 1.0)
    float hitsoundVolumeTrim;        // 0.0 .. 2.0 (default 1.0)
    float latencyCompensationMs;     // -50.0 .. +50.0 ms (default 0.0)
    int32_t autoCompensateLatency;   // 1 = subtract ASIO outputLatency in GetPosition
    int32_t enableSoftLimiter;       // 1 = transparent soft clip above -0.5dBFS
    int32_t resamplerQuality;        // 0 = linear, 1 = 4-pt cubic Hermite
    int32_t useTimeInfoSync;         // 1 = use ASIO bufferSwitchTimeInfo when available
    int32_t outputChannelOffset;     // 0 = outputs 0 & 1 (stereo pair index * 2)
    int32_t nativeMusic;             // Next attach: leave BGM on the game's BASS output

    // --- Live Telemetry (written by OsuAsioHook.dll) ---
    volatile uint32_t telemetrySeq;
    volatile uint32_t hookAttached;      // 1 when DLL loaded & hooks installed
    volatile uint32_t osuPid;            // PID of hooked osu!.exe
    volatile uint32_t asioRunning;       // 1 when ASIO started and streaming
    volatile int32_t asioErrorCode;      // 0 = OK, else ASIOError / HRESULT
    int32_t activeNativeMusic;           // Route chosen before installing the hooks

    char activeDriverName[128];
    char lastErrorMsg[256];

    double sampleRate;
    int32_t bufferSize;
    int32_t minBufferSize;
    int32_t maxBufferSize;
    int32_t preferredDriverBufSize;
    int32_t bufferGranularity;
    int32_t inputLatencySamples;
    int32_t outputLatencySamples;
    int32_t sampleType;
    int32_t outputChannelCount;

    float peakL;
    float peakR;
    float musicPeakL;
    float musicPeakR;
    float sfxPeakL;
    float sfxPeakR;
    float cpuLoadPercent;

    int32_t activeSampleVoices;
    int32_t loadedSampleCount;
    int32_t activeMusicStreams;
    int32_t musicPlaying;
    double musicPositionMs;
    double musicLengthMs;
    float musicRateRatio;
    float musicEffectiveFreq;

    uint64_t callbackCount;
    uint32_t xrunCount;
    uint32_t hookedBassCount;
    uint32_t hookedBassFxCount;
    uint64_t lastHeartbeatMs;
};
#pragma pack(pop)
