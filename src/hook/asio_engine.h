#pragma once

#include "asio_raw.h"
#include <stdint.h>
#include <string>
#include <vector>
#include <atomic>

namespace osuasio {

struct AsioDriverDesc {
    std::string name;
    std::string clsidStr;
    CLSID clsid{};
    std::string dllPath;
};

struct AsioEngineConfig {
    std::string preferredDriverName;
    int32_t preferredSampleRate = 0;   // 0 = driver default
    int32_t preferredBufferSize = 0;   // 0 = driver preferred, -1 = driver hardware minimum, >0 = exact/nearest samples
    int32_t outputChannelOffset = 0;   // 0 = L/R on outputs 0/1
    bool useTimeInfo = true;
};

struct AsioDriverCaps {
    bool valid = false;
    std::string driverName;
    std::string errorMsg;
    double currentSampleRate = 44100.0;
    long minBufferSize = 0;
    long maxBufferSize = 0;
    long preferredBufferSize = 0;
    long granularity = 0;
    long outputChannels = 0;
    ASIOSampleType sampleType = ASIOSTInt32LSB;
};

struct AsioStatus {
    bool running = false;
    bool initialized = false;
    int32_t lastError = 0;
    std::string activeDriverName;
    std::string lastErrorMsg;
    double sampleRate = 44100.0;
    long bufferSize = 256;
    long minBufferSize = 64;
    long maxBufferSize = 2048;
    long preferredBufferSize = 256;
    long granularity = 0;
    long inputLatency = 0;
    long outputLatency = 0;
    long outputChannelCount = 2;
    ASIOSampleType sampleType = ASIOSTInt32LSB;
    bool postOutputSupported = false;
};

// Render callback invoked on the real-time ASIO audio thread.
// Must fill `outL[0..frames-1]` and `outR[0..frames-1]` with stereo float32 in [-1, 1].
typedef void (*AsioRenderCallback)(float* outL, float* outR, long frames, double sampleRate, int64_t qpcTimestamp, void* user);

class AsioEngine {
public:
    AsioEngine();
    ~AsioEngine();

    static std::vector<AsioDriverDesc> EnumerateDrivers();
    static AsioDriverCaps QueryDriverCaps(const std::string& preferredDriverName);

    bool Start(const AsioEngineConfig& cfg, AsioRenderCallback cb, void* user);
    void Stop();
    void FastShutdownOnProcessExit();
    bool Restart(const AsioEngineConfig& cfg);
    bool OpenControlPanel();
    void RequestControlPanel();

    bool IsRunning() const { return running_.load(std::memory_order_acquire); }
    AsioStatus GetStatus() const;
    double GetSampleRate() const { return sampleRate_.load(std::memory_order_acquire); }
    long GetBufferSize() const { return bufferSize_.load(std::memory_order_acquire); }
    long GetOutputLatencySamples() const { return outputLatency_.load(std::memory_order_acquire); }
    uint64_t GetCallbackCount() const { return callbackCount_.load(std::memory_order_relaxed); }
    uint32_t GetXrunCount() const { return xrunCount_.load(std::memory_order_relaxed); }
    float GetCpuLoadPercent() const { return cpuLoadPercent_.load(std::memory_order_relaxed); }
    void ResetXruns() { xrunCount_.store(0, std::memory_order_relaxed); }

    // Internal ASIO C callbacks
    void OnBufferSwitch(long doubleBufferIndex, ASIOBool directProcess);
    void OnSampleRateDidChange(ASIOSampleRate sRate);
    long OnAsioMessage(long selector, long value, void* message, double* opt);

private:
    friend struct AsioBoundaryFixture;
    static ASIOError ReadChannelFormat(IASIOObj* driver, ASIOChannelInfo& info);
    static DWORD WINAPI StaThreadProc(LPVOID param);
    static DWORD WINAPI MockClockThreadProc(LPVOID param);
    void RunStaLoop();
    void RunMockClockLoop();

    bool InternalInitAndStart(const AsioEngineConfig& cfg);
    bool TryOpenSingleDriver(const AsioDriverDesc& chosen, const AsioEngineConfig& cfg, int32_t& outErr, std::string& outErrMsg);
    void InternalStopAndRelease();
    bool EnsureStaThreadStarted();
    void ConvertFloatToAsioBuffer(const float* src, void* dst, long frames, ASIOSampleType type);

    enum class StaCmdType {
        None,
        Start,
        Stop,
        Restart,
        ControlPanel,
        Quit
    };

    bool SendCommand(StaCmdType cmd, const AsioEngineConfig* cfg = nullptr,
                     AsioRenderCallback cb = nullptr, void* user = nullptr);
    SRWLOCK submitLock_ = SRWLOCK_INIT;
    AsioRenderCallback pendingCallback_ = nullptr;
    void* pendingUser_ = nullptr;
    HANDLE staThread_ = nullptr;
    DWORD staThreadId_ = 0;
    HANDLE mockThread_ = nullptr;
    std::atomic<bool> mockStop_{false};
    bool processExiting_ = false;
    HWND hiddenWnd_ = nullptr;
    HANDLE panelRequestEvent_ = nullptr;
    HANDLE cmdReadyEvent_ = nullptr;
    HANDLE cmdDoneEvent_ = nullptr;
    CRITICAL_SECTION cmdCs_{};
    mutable CRITICAL_SECTION statusCs_{};

    StaCmdType pendingCmd_ = StaCmdType::None;
    AsioEngineConfig pendingCfg_{};
    bool pendingResult_ = false;
    std::atomic<bool> resetRequested_{false};

    IASIOObj* driver_ = nullptr;
    ASIOBufferInfo bufInfos_[2]{};
    ASIOChannelInfo chanInfos_[2]{};
    ASIOCallbacks callbacks_{};
    bool buffersCreated_ = false;
    bool driverStarted_ = false;
    bool postOutputSupported_ = false;

    AsioRenderCallback renderCb_ = nullptr;
    void* renderUser_ = nullptr;

    std::vector<float> mixBufL_;
    std::vector<float> mixBufR_;

    AsioEngineConfig activeCfg_{};
    AsioStatus status_{};

    std::atomic<bool> running_{false};
    std::atomic<double> sampleRate_{44100.0};
    std::atomic<long> bufferSize_{256};
    std::atomic<long> inputLatency_{0};
    std::atomic<long> outputLatency_{256};
    std::atomic<uint64_t> callbackCount_{0};
    std::atomic<uint32_t> xrunCount_{0};
    std::atomic<float> cpuLoadPercent_{0.0f};
    double qpcInvFreq_ = 0.0;
};

} // namespace osuasio
