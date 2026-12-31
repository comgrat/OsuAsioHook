#pragma once

#include <mutex>

#include "bass_defs.h"
#include "asio_engine.h"
#include "mixer_engine.h"
#include "shared_ipc.h"
#include <windows.h>

namespace osuasio {

class HookController {
public:
    static HookController& Instance();

    void OnProcessAttach(HMODULE selfModule);
    void OnProcessDetach(bool processTerminating);

    bool TryHookBassModule(HMODULE hBass);
    bool TryHookBassFxModule(HMODULE hBassFx);

    // Accessors for hooks
    AsioEngine& Asio() { return asio_; }
    MixerEngine& Mixer() { return mixer_; }
    const BassApi& RealBass() const { return realBass_; }
    bool NativeMusic() const { return nativeMusic_; }
    bool UseAsioSamples() const { return !nativeMusic_ || asio_.IsRunning(); }
    OsuAsioSharedState* SharedState() { return shared_; }

    uint32_t HookedBassCount() const { return hookedBassCount_.load(std::memory_order_relaxed); }
    uint32_t HookedBassFxCount() const { return hookedBassFxCount_.load(std::memory_order_relaxed); }

    // Virtual device table helpers
    void RefreshVirtualDevices();
    BOOL VirtualGetDeviceInfo(DWORD device, BASS_DEVICEINFO* info);
    DWORD VirtualGetDevice() const;
    BOOL VirtualSetDevice(DWORD device);
    BOOL VirtualGetInfo(BASS_INFO* info);
    BOOL VirtualInit(int device, DWORD freq, DWORD flags, HWND win, const void* dsguid);
    BOOL VirtualFree();

    // Native BASS owns the playback device and all streams in split mode.
    BOOL NativeInit(int device, DWORD freq, DWORD flags, HWND win, const void* dsguid);
    BOOL NativeFree();

    // Config helpers
    void ApplyConfigFromShared(bool allowAsioRestart);
    void LoadConfigFromIni();
    void PublishTelemetry();

    // Runtime state
    bool IsBassInitialized() const { return bassInitialized_.load(std::memory_order_acquire); }
    void SetLastVirtualError(int err) { lastVirtualError_ = err; }
    int GetLastVirtualError() const { return lastVirtualError_; }

private:
    HookController();
    ~HookController();

    static void RenderBridge(float* outL, float* outR, long frames, double sampleRate, int64_t qpcTimestamp, void* user);
    static DWORD WINAPI IpcThreadProc(LPVOID param);
    void RunIpcLoop();
    void InitSharedMemory();
    void InstallLoaderHooks();
    void RemoveAllHooks();
    void StartSampleOutput();

    HMODULE selfModule_ = nullptr;
    HMODULE hBass_ = nullptr;
    HMODULE hBassFx_ = nullptr;

    BassApi realBass_{};
    AsioEngine asio_;
    MixerEngine mixer_;

    CRITICAL_SECTION hookCs_{};
    CRITICAL_SECTION devCs_{};

    struct VirtualDeviceEntry {
        std::string name;
        std::string driver;
        std::string asioDriverName;
        bool isNoSound = false;
    };
    std::vector<VirtualDeviceEntry> virtualDevices_;
    DWORD activeVirtualDevice_ = 1;
    std::atomic<bool> bassInitialized_{false};
    std::atomic<bool> bassStarted_{false};
    bool nativeMusic_ = true; // Fixed before installing hooks for the lifetime of the process.
    std::atomic<bool> sampleStartPending_{false};
    std::mutex nativeDeviceMutex_;
    std::atomic<bool> hotAttachPendingReinit_{false};
    DWORD hotAttachOldDevIndex_ = 1;
    std::string hotAttachOldDevName_;
    std::string hotAttachOldDevDriver_;
    int lastVirtualError_ = BASS_OK;

    std::atomic<uint32_t> hookedBassCount_{0};
    std::atomic<uint32_t> hookedBassFxCount_{0};
    std::atomic<bool> shuttingDown_{false};

    HANDLE shmHandle_ = nullptr;
    OsuAsioSharedState* shared_ = nullptr;
    HANDLE cmdEvent_ = nullptr;
    HANDLE ipcThread_ = nullptr;
    std::mutex telemetryMutex_;
    std::mutex configMutex_;
    AsioEngineConfig CurrentConfig();
    std::atomic<uint32_t> lastConfigSeq_{0};

    AsioEngineConfig currentAsioCfg_{};
};

} // namespace osuasio
