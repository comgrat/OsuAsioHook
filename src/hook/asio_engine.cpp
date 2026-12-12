#include "asio_engine.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <cstdio>

namespace osuasio {

namespace {

static AsioEngine* g_activeEngine = nullptr;

static void __cdecl StaticBufferSwitch(long doubleBufferIndex, ASIOBool directProcess) {
    AsioEngine* eng = g_activeEngine;
    if (eng) eng->OnBufferSwitch(doubleBufferIndex, directProcess);
}

static void __cdecl StaticSampleRateDidChange(ASIOSampleRate sRate) {
    AsioEngine* eng = g_activeEngine;
    if (eng) eng->OnSampleRateDidChange(sRate);
}

static long __cdecl StaticAsioMessage(long selector, long value, void* message, double* opt) {
    AsioEngine* eng = g_activeEngine;
    if (eng) return eng->OnAsioMessage(selector, value, message, opt);
    return 0;
}

static ASIOTime* __cdecl StaticBufferSwitchTimeInfo(ASIOTime* params, long doubleBufferIndex, ASIOBool directProcess) {
    AsioEngine* eng = g_activeEngine;
    if (eng) eng->OnBufferSwitch(doubleBufferIndex, directProcess);
    return params;
}

static LRESULT CALLBACK HiddenWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    return DefWindowProcW(hwnd, msg, wp, lp);
}

static std::string ToLowerStr(const std::string& s) {
    std::string out = s;
    for (char& c : out) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return out;
}

static bool IsGenericWrapperDriver(const std::string& name) {
    std::string low = ToLowerStr(name);
    return low.find("asio4all") != std::string::npos ||
           low.find("fl studio") != std::string::npos ||
           low.find("flexasio") != std::string::npos ||
           low.find("generic low latency") != std::string::npos;
}

static bool IsSupportedSampleType(ASIOSampleType type) {
    return (type >= ASIOSTInt16MSB && type <= ASIOSTFloat64MSB) ||
           (type >= ASIOSTInt32MSB16 && type <= ASIOSTInt32MSB24) ||
           (type >= ASIOSTInt16LSB && type <= ASIOSTFloat64LSB) ||
           (type >= ASIOSTInt32LSB16 && type <= ASIOSTInt32LSB24);
}

static inline uint16_t Swap16(uint16_t v) {
    return static_cast<uint16_t>((v >> 8) | (v << 8));
}

static inline uint32_t Swap32(uint32_t v) {
    return ((v & 0x000000FFu) << 24) |
           ((v & 0x0000FF00u) << 8)  |
           ((v & 0x00FF0000u) >> 8)  |
           ((v & 0xFF000000u) >> 24);
}

static inline uint64_t Swap64(uint64_t v) {
    uint32_t lo = Swap32(static_cast<uint32_t>(v & 0xFFFFFFFFull));
    uint32_t hi = Swap32(static_cast<uint32_t>(v >> 32));
    return (static_cast<uint64_t>(lo) << 32) | hi;
}

static inline double ClampSample(float v) {
    if (v > 1.0f) return 1.0;
    if (v < -1.0f) return -1.0;
    if (!(v == v)) return 0.0; // NaN guard
    return static_cast<double>(v);
}

static constexpr UINT WM_ASIO_RESET = WM_APP + 102;

} // namespace

AsioEngine::AsioEngine() {
    InitializeCriticalSection(&cmdCs_);
    InitializeCriticalSection(&statusCs_);
    panelRequestEvent_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    cmdReadyEvent_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    cmdDoneEvent_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);

    LARGE_INTEGER freq{};
    QueryPerformanceFrequency(&freq);
    qpcInvFreq_ = (freq.QuadPart > 0) ? (1.0 / static_cast<double>(freq.QuadPart)) : 0.0;
    // IMPORTANT: Do NOT create STA thread here (may run inside DllMain loader lock!).
    // STA thread is lazily created on first Start() / OpenControlPanel() call.
}

bool AsioEngine::EnsureStaThreadStarted() {
    if (staThread_) return true;
    if (!cmdReadyEvent_ || !cmdDoneEvent_ || !panelRequestEvent_) return false;
    staThread_ = CreateThread(nullptr, 0, StaThreadProc, this, 0, &staThreadId_);
    if (!staThread_) return false;
    HANDLE waits[] = {cmdDoneEvent_, staThread_};
    return WaitForMultipleObjects(2, waits, FALSE, INFINITE) == WAIT_OBJECT_0;
}

AsioEngine::~AsioEngine() {
    if (processExiting_) return;
    if (staThread_) {
        SendCommand(StaCmdType::Quit);
        WaitForSingleObject(staThread_, INFINITE);
        CloseHandle(staThread_);
    }
    if (panelRequestEvent_) CloseHandle(panelRequestEvent_);
    if (cmdReadyEvent_) CloseHandle(cmdReadyEvent_);
    if (cmdDoneEvent_) CloseHandle(cmdDoneEvent_);
    DeleteCriticalSection(&cmdCs_);
    DeleteCriticalSection(&statusCs_);
}

void AsioEngine::FastShutdownOnProcessExit() {
    processExiting_ = true;
    running_.store(false, std::memory_order_release);
    mockStop_.store(true, std::memory_order_release);
}

std::vector<AsioDriverDesc> AsioEngine::EnumerateDrivers() {
    std::vector<AsioDriverDesc> list;
    HKEY hAsio = nullptr;
    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, "SOFTWARE\\ASIO", 0, KEY_READ, &hAsio) != ERROR_SUCCESS) {
        return list;
    }

    char subName[256];
    for (DWORD idx = 0;; ++idx) {
        DWORD nameLen = sizeof(subName);
        if (RegEnumKeyExA(hAsio, idx, subName, &nameLen, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS) {
            break;
        }
        HKEY hDrv = nullptr;
        if (RegOpenKeyExA(hAsio, subName, 0, KEY_READ, &hDrv) != ERROR_SUCCESS) {
            continue;
        }

        char clsidBuf[128]{};
        DWORD clsidSize = sizeof(clsidBuf);
        DWORD type = 0;
        if (RegQueryValueExA(hDrv, "CLSID", nullptr, &type, reinterpret_cast<LPBYTE>(clsidBuf), &clsidSize) == ERROR_SUCCESS) {
            char descBuf[256]{};
            DWORD descSize = sizeof(descBuf);
            std::string displayName = subName;
            if (RegQueryValueExA(hDrv, "Description", nullptr, &type, reinterpret_cast<LPBYTE>(descBuf), &descSize) == ERROR_SUCCESS && descBuf[0] != '\0') {
                displayName = descBuf;
            }

            wchar_t wClsid[128]{};
            MultiByteToWideChar(CP_ACP, 0, clsidBuf, -1, wClsid, 128);
            CLSID clsid{};
            if (SUCCEEDED(CLSIDFromString(wClsid, &clsid))) {
                // Verify InprocServer32 DLL exists for this 32-bit process
                std::string inprocKey = std::string("CLSID\\") + clsidBuf + "\\InprocServer32";
                HKEY hInproc = nullptr;
                std::string dllPath;
                if (RegOpenKeyExA(HKEY_CLASSES_ROOT, inprocKey.c_str(), 0, KEY_READ, &hInproc) == ERROR_SUCCESS) {
                    char pathBuf[MAX_PATH]{};
                    DWORD pathSize = sizeof(pathBuf);
                    if (RegQueryValueExA(hInproc, nullptr, nullptr, &type, reinterpret_cast<LPBYTE>(pathBuf), &pathSize) == ERROR_SUCCESS) {
                        dllPath = pathBuf;
                    }
                    RegCloseKey(hInproc);
                }

                if (!dllPath.empty()) {
                    // Note: verify InprocServer32 key exists; avoid rejecting valid COM servers if FS attributes are restricted
                    AsioDriverDesc d;
                    d.name = displayName;
                    d.clsidStr = clsidBuf;
                    d.clsid = clsid;
                    d.dllPath = dllPath;
                    list.push_back(d);
                }
            }
        }
        RegCloseKey(hDrv);
    }

    RegCloseKey(hAsio);
    return list;
}

DWORD WINAPI AsioEngine::StaThreadProc(LPVOID param) {
    static_cast<AsioEngine*>(param)->RunStaLoop();
    return 0;
}

void AsioEngine::RunStaLoop() {
    HRESULT hrCom = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

    WNDCLASSW wc{};
    wc.lpfnWndProc = HiddenWndProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"OsuAsioBridge_HiddenStaWnd";
    RegisterClassW(&wc);

    hiddenWnd_ = CreateWindowExW(
        0, wc.lpszClassName, L"OsuAsioBridge",
        WS_OVERLAPPED, 0, 0, 1, 1,
        nullptr, nullptr, wc.hInstance, nullptr);

    // Signal constructor that STA thread & HWND are ready
    MSG msg{};
    PeekMessageW(&msg, nullptr, 0, 0, PM_NOREMOVE);
    SetEvent(cmdDoneEvent_);
    HANDLE requests[] = {cmdReadyEvent_, panelRequestEvent_};
    bool quit = false;
    while (!quit) {
        DWORD wake = MsgWaitForMultipleObjectsEx(2, requests, INFINITE, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
        if (wake == WAIT_OBJECT_0 + 1) {
            if (driver_ && driver_->lpVtbl->controlPanel) driver_->lpVtbl->controlPanel(driver_);
            continue;
        }
        if (wake == WAIT_OBJECT_0 + 2) {
            if (!PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) continue;
            if (msg.message == WM_QUIT) break;
        } else if (wake != WAIT_OBJECT_0) {
            break;
        }

        if (wake == WAIT_OBJECT_0) {
            EnterCriticalSection(&cmdCs_);
            StaCmdType cmd = pendingCmd_;
            AsioEngineConfig cfg = pendingCfg_;
            pendingCmd_ = StaCmdType::None;
            LeaveCriticalSection(&cmdCs_);

            bool res = true;
            switch (cmd) {
            case StaCmdType::Start:
                InternalStopAndRelease();
                renderCb_ = pendingCallback_;
                renderUser_ = pendingUser_;
                res = InternalInitAndStart(cfg);
                break;
            case StaCmdType::Stop:
                InternalStopAndRelease();
                res = true;
                break;
            case StaCmdType::Restart:
                InternalStopAndRelease();
                res = InternalInitAndStart(cfg);
                break;
            case StaCmdType::ControlPanel:
                res = driver_ && driver_->lpVtbl->controlPanel &&
                      driver_->lpVtbl->controlPanel(driver_) == ASE_OK;
                break;
            case StaCmdType::Quit:
                InternalStopAndRelease();
                quit = true;
                res = true;
                break;
            default:
                break;
            }

            EnterCriticalSection(&cmdCs_);
            pendingResult_ = res;
            LeaveCriticalSection(&cmdCs_);
            SetEvent(cmdDoneEvent_);
        } else if (msg.message == WM_ASIO_RESET) {
            if (resetRequested_.exchange(false, std::memory_order_acq_rel)) {
                AsioEngineConfig cfg = activeCfg_;
                InternalStopAndRelease();
                Sleep(40);
                InternalInitAndStart(cfg);
            }
        } else {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }

    InternalStopAndRelease();

    if (hiddenWnd_) {
        DestroyWindow(hiddenWnd_);
        hiddenWnd_ = nullptr;
    }
    if (SUCCEEDED(hrCom)) {
        CoUninitialize();
    }
}

bool AsioEngine::SendCommand(StaCmdType cmd, const AsioEngineConfig* cfg, AsioRenderCallback cb, void* user) {
    // One outstanding request owns the mailbox and its completion event.
    AcquireSRWLockExclusive(&submitLock_);
    bool ok = false;
    if ((cmd == StaCmdType::Stop && !staThread_) || processExiting_) {
        ReleaseSRWLockExclusive(&submitLock_);
        return true;
    }
    if (EnsureStaThreadStarted()) {
        EnterCriticalSection(&cmdCs_);
        pendingCmd_ = cmd;
        if (cfg) pendingCfg_ = *cfg;
        pendingCallback_ = cb;
        pendingUser_ = user;
        pendingResult_ = false;
        ResetEvent(cmdDoneEvent_);
        LeaveCriticalSection(&cmdCs_);
        if (SetEvent(cmdReadyEvent_)) {
            HANDLE waits[] = {cmdDoneEvent_, staThread_};
            if (WaitForMultipleObjects(2, waits, FALSE, INFINITE) == WAIT_OBJECT_0) {
                EnterCriticalSection(&cmdCs_);
                ok = pendingResult_;
                LeaveCriticalSection(&cmdCs_);
            }
        }
    }
    ReleaseSRWLockExclusive(&submitLock_);
    return ok;
}

bool AsioEngine::Start(const AsioEngineConfig& cfg, AsioRenderCallback cb, void* user) {
    return SendCommand(StaCmdType::Start, &cfg, cb, user);
}

void AsioEngine::Stop() {
    SendCommand(StaCmdType::Stop);
}

bool AsioEngine::Restart(const AsioEngineConfig& cfg) {
    return SendCommand(StaCmdType::Restart, &cfg);
}

bool AsioEngine::OpenControlPanel() {
    return SendCommand(StaCmdType::ControlPanel);
}

void AsioEngine::RequestControlPanel() {
    // The IPC publisher keeps running while a modal driver dialog owns the STA.
    if (IsRunning()) SetEvent(panelRequestEvent_);
}

AsioStatus AsioEngine::GetStatus() const {
    EnterCriticalSection(&statusCs_);
    AsioStatus s = status_;
    LeaveCriticalSection(&statusCs_);
    // Driver callbacks update the same values used by the mixer without locking the UI.
    s.sampleRate = GetSampleRate();
    s.inputLatency = inputLatency_.load(std::memory_order_acquire);
    s.outputLatency = GetOutputLatencySamples();
    return s;
}

bool AsioEngine::InternalInitAndStart(const AsioEngineConfig& cfg) {
    InternalStopAndRelease();
    activeCfg_ = cfg;

    // Optional deterministic software-clock backend strictly for automated self-testing
    if (cfg.preferredDriverName == "__MOCK_ASIO__") {
        double sr = (cfg.preferredSampleRate > 0) ? static_cast<double>(cfg.preferredSampleRate) : 48000.0;
        long bs = (cfg.preferredBufferSize < 0) ? 8 : ((cfg.preferredBufferSize > 0) ? cfg.preferredBufferSize : 128);
        if (bs < 8) bs = 8;
        mixBufL_.assign(static_cast<size_t>(bs), 0.0f);
        mixBufR_.assign(static_cast<size_t>(bs), 0.0f);
        sampleRate_.store(sr, std::memory_order_release);
        bufferSize_.store(bs, std::memory_order_release);
        inputLatency_.store(bs, std::memory_order_release);
        outputLatency_.store(bs, std::memory_order_release);
        mockStop_.store(false, std::memory_order_release);
        running_.store(true, std::memory_order_release);

        EnterCriticalSection(&statusCs_);
        status_.running = true;
        status_.initialized = true;
        status_.lastError = ASE_OK;
        status_.activeDriverName = "Mock ASIO (Self-Test)";
        status_.lastErrorMsg.clear();
        status_.bufferSize = bs;
        status_.minBufferSize = 8;
        status_.maxBufferSize = 2048;
        status_.preferredBufferSize = bs;
        status_.granularity = 8;
        status_.outputChannelCount = 2;
        status_.sampleType = ASIOSTFloat32LSB;
        status_.postOutputSupported = true;
        LeaveCriticalSection(&statusCs_);

        mockThread_ = CreateThread(nullptr, 0, MockClockThreadProc, this, 0, nullptr);
        return mockThread_ != nullptr;
    }

    auto setFail = [&](int32_t code, const std::string& msg) {
        EnterCriticalSection(&statusCs_);
        status_.running = false;
        status_.initialized = false;
        status_.lastError = code;
        status_.lastErrorMsg = msg;
        LeaveCriticalSection(&statusCs_);
        running_.store(false, std::memory_order_release);
    };

    std::vector<AsioDriverDesc> drivers = EnumerateDrivers();
    if (drivers.empty()) {
        setFail(ASE_NotPresent, "No 32-bit ASIO drivers found in Windows registry.");
        return false;
    }

    // Build priority order of candidate drivers to try
    std::vector<size_t> order;
    auto pushUnique = [&](size_t idx) {
        if (std::find(order.begin(), order.end(), idx) == order.end()) order.push_back(idx);
    };

    if (!cfg.preferredDriverName.empty()) {
        std::string wantLow = ToLowerStr(cfg.preferredDriverName);
        for (size_t i = 0; i < drivers.size(); ++i) {
            if (ToLowerStr(drivers[i].name) == wantLow) pushUnique(i);
        }
        for (size_t i = 0; i < drivers.size(); ++i) {
            if (ToLowerStr(drivers[i].name).find(wantLow) != std::string::npos) pushUnique(i);
        }
    } else {
        // Priority 1: Dedicated external/pro USB DAC ASIO drivers (non-Realtek, non-ASIO4ALL)
        for (size_t i = 0; i < drivers.size(); ++i) {
            std::string low = ToLowerStr(drivers[i].name);
            if (!IsGenericWrapperDriver(drivers[i].name) && low.find("realtek") == std::string::npos) {
                pushUnique(i);
            }
        }
        // Priority 2: Other hardware ASIO drivers (e.g. Realtek ASIO)
        for (size_t i = 0; i < drivers.size(); ++i) {
            if (!IsGenericWrapperDriver(drivers[i].name)) pushUnique(i);
        }
        // Priority 3: Generic wrappers (ASIO4ALL / FlexASIO / FL Studio ASIO)
        for (size_t i = 0; i < drivers.size(); ++i) pushUnique(i);
    }

    int32_t lastErr = ASE_NotPresent;
    std::string lastErrMsg = "Failed to initialize any ASIO driver.";
    for (size_t idx : order) {
        if (TryOpenSingleDriver(drivers[idx], cfg, lastErr, lastErrMsg)) {
            return true;
        }
        InternalStopAndRelease();
    }

    setFail(lastErr, lastErrMsg);
    return false;
}

ASIOError AsioEngine::ReadChannelFormat(IASIOObj* driver, ASIOChannelInfo& info) {
    ASIOError err = driver->lpVtbl->getChannelInfo(driver, &info);
    if (err != ASE_OK) return err;
    return IsSupportedSampleType(info.type) ? ASE_OK : ASE_InvalidMode;
}

bool AsioEngine::TryOpenSingleDriver(const AsioDriverDesc& chosen, const AsioEngineConfig& cfg, int32_t& outErr, std::string& outErrMsg) {
    void* pObj = nullptr;
    HRESULT hr = CoCreateInstance(chosen.clsid, nullptr, CLSCTX_INPROC_SERVER, chosen.clsid, &pObj);
    if (FAILED(hr) || !pObj) {
        char buf[192];
        snprintf(buf, sizeof(buf), "CoCreateInstance failed for '%s' (HRESULT 0x%08lX)", chosen.name.c_str(), static_cast<unsigned long>(hr));
        outErr = static_cast<int32_t>(hr);
        outErrMsg = buf;
        return false;
    }

    driver_ = static_cast<IASIOObj*>(pObj);

    if (!driver_->lpVtbl->init(driver_, hiddenWnd_)) {
        char drvErr[256]{};
        driver_->lpVtbl->getErrorMessage(driver_, drvErr);
        std::string msg = "IASIO::init failed for '" + chosen.name + "'";
        if (drvErr[0]) msg += std::string(": ") + drvErr;
        outErr = ASE_HWMalfunction;
        outErrMsg = msg;
        return false;
    }

    long inChans = 0, outChans = 0;
    ASIOError err = driver_->lpVtbl->getChannels(driver_, &inChans, &outChans);
    if (err != ASE_OK || outChans < 2) {
        char buf[192];
        snprintf(buf, sizeof(buf), "getChannels failed for '%s' (err=%ld, outChans=%ld)", chosen.name.c_str(), err, outChans);
        outErr = err;
        outErrMsg = buf;
        return false;
    }

    long minSz = 64, maxSz = 2048, prefSz = 256, gran = 0;
    err = driver_->lpVtbl->getBufferSize(driver_, &minSz, &maxSz, &prefSz, &gran);
    if (err != ASE_OK || prefSz <= 0) {
        outErr = err;
        outErrMsg = "getBufferSize failed for '" + chosen.name + "'";
        return false;
    }

    // Choose sample rate
    ASIOSampleRate curRate = 44100.0;
    driver_->lpVtbl->getSampleRate(driver_, &curRate);
    if (curRate < 8000.0 || curRate > 768000.0) curRate = 48000.0;

    if (cfg.preferredSampleRate > 0) {
        ASIOSampleRate targetRate = static_cast<ASIOSampleRate>(cfg.preferredSampleRate);
        if (std::fabs(curRate - targetRate) > 1.0 && driver_->lpVtbl->canSampleRate(driver_, targetRate) == ASE_OK) {
            if (driver_->lpVtbl->setSampleRate(driver_, targetRate) == ASE_OK) {
                curRate = targetRate;
                driver_->lpVtbl->getSampleRate(driver_, &curRate);
            }
        }
    }

    // Choose buffer size:
    // -1 => driver hardware minimum (minSz)
    //  0 => driver preferred (prefSz)
    // >0 => user-requested exact or nearest valid granularity in [minSz, maxSz]
    long chosenBuf = prefSz;
    if (cfg.preferredBufferSize < 0) {
        chosenBuf = (minSz > 0) ? minSz : prefSz;
    } else if (cfg.preferredBufferSize > 0) {
        long want = cfg.preferredBufferSize;
        if (want < minSz) want = minSz;
        if (want > maxSz) want = maxSz;
        if (gran > 0) {
            want = minSz + ((want - minSz + gran / 2) / gran) * gran;
            if (want > maxSz) want = maxSz;
        } else if (gran == -1) {
            long p2 = (minSz > 0) ? minSz : 8;
            while (p2 * 2 <= want && p2 * 2 <= maxSz) p2 *= 2;
            want = p2;
        } else if (minSz == maxSz) {
            want = prefSz;
        }
        chosenBuf = want;
    }

    long chOff = cfg.outputChannelOffset;
    if (chOff < 0 || chOff >= outChans - 1) chOff = 0;

    bufInfos_[0].isInput = ASIOFalse;
    bufInfos_[0].channelNum = chOff;
    bufInfos_[0].buffers[0] = nullptr;
    bufInfos_[0].buffers[1] = nullptr;

    bufInfos_[1].isInput = ASIOFalse;
    bufInfos_[1].channelNum = chOff + 1;
    bufInfos_[1].buffers[0] = nullptr;
    bufInfos_[1].buffers[1] = nullptr;

    callbacks_.bufferSwitch = StaticBufferSwitch;
    callbacks_.sampleRateDidChange = StaticSampleRateDidChange;
    callbacks_.asioMessage = StaticAsioMessage;
    callbacks_.bufferSwitchTimeInfo = cfg.useTimeInfo ? StaticBufferSwitchTimeInfo : nullptr;

    mixBufL_.assign(static_cast<size_t>(chosenBuf), 0.0f);
    mixBufR_.assign(static_cast<size_t>(chosenBuf), 0.0f);

    g_activeEngine = this;

    err = driver_->lpVtbl->createBuffers(driver_, bufInfos_, 2, chosenBuf, &callbacks_);
    if (err != ASE_OK && chosenBuf != prefSz) {
        chosenBuf = prefSz;
        mixBufL_.assign(static_cast<size_t>(chosenBuf), 0.0f);
        mixBufR_.assign(static_cast<size_t>(chosenBuf), 0.0f);
        err = driver_->lpVtbl->createBuffers(driver_, bufInfos_, 2, chosenBuf, &callbacks_);
    }
    if (err != ASE_OK) {
        char buf[192];
        snprintf(buf, sizeof(buf), "createBuffers failed for '%s' (err=%ld, buf=%ld)", chosen.name.c_str(), err, chosenBuf);
        outErr = err;
        outErrMsg = buf;
        return false;
    }
    buffersCreated_ = true;

    for (int c = 0; c < 2; ++c) {
        memset(&chanInfos_[c], 0, sizeof(ASIOChannelInfo));
        chanInfos_[c].channel = bufInfos_[c].channelNum;
        chanInfos_[c].isInput = ASIOFalse;
        err = ReadChannelFormat(driver_, chanInfos_[c]);
        if (err != ASE_OK) {
            outErr = err;
            outErrMsg = "Unsupported or unavailable ASIO output channel format";
            return false;
        }
    }

    long inLat = 0, outLat = chosenBuf;
    if (driver_->lpVtbl->getLatencies(driver_, &inLat, &outLat) != ASE_OK) {
        outLat = chosenBuf;
    }

    postOutputSupported_ = (driver_->lpVtbl->outputReady(driver_) == ASE_OK);

    sampleRate_.store(curRate, std::memory_order_release);
    bufferSize_.store(chosenBuf, std::memory_order_release);
    inputLatency_.store(inLat, std::memory_order_release);
    outputLatency_.store(outLat, std::memory_order_release);

    for (int c = 0; c < 2; ++c) {
        if (bufInfos_[c].buffers[0]) ConvertFloatToAsioBuffer(mixBufL_.data(), bufInfos_[c].buffers[0], chosenBuf, chanInfos_[c].type);
        if (bufInfos_[c].buffers[1]) ConvertFloatToAsioBuffer(mixBufL_.data(), bufInfos_[c].buffers[1], chosenBuf, chanInfos_[c].type);
    }

    err = driver_->lpVtbl->start(driver_);
    if (err != ASE_OK) {
        char buf[192];
        snprintf(buf, sizeof(buf), "IASIO::start failed for '%s' (err=%ld)", chosen.name.c_str(), err);
        outErr = err;
        outErrMsg = buf;
        return false;
    }
    driverStarted_ = true;
    running_.store(true, std::memory_order_release);

    EnterCriticalSection(&statusCs_);
    status_.running = true;
    status_.initialized = true;
    status_.lastError = ASE_OK;
    status_.activeDriverName = chosen.name;
    status_.lastErrorMsg.clear();
    status_.bufferSize = chosenBuf;
    status_.minBufferSize = minSz;
    status_.maxBufferSize = maxSz;
    status_.preferredBufferSize = prefSz;
    status_.granularity = gran;
    status_.outputChannelCount = outChans;
    status_.sampleType = chanInfos_[0].type;
    status_.postOutputSupported = postOutputSupported_;
    LeaveCriticalSection(&statusCs_);

    return true;
}

DWORD WINAPI AsioEngine::MockClockThreadProc(LPVOID param) {
    static_cast<AsioEngine*>(param)->RunMockClockLoop();
    return 0;
}

void AsioEngine::RunMockClockLoop() {
    LARGE_INTEGER freq{}, nextTick{};
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&nextTick);

    while (!mockStop_.load(std::memory_order_acquire) && running_.load(std::memory_order_acquire)) {
        const long frames = bufferSize_.load(std::memory_order_acquire);
        const double sr = sampleRate_.load(std::memory_order_acquire);
        LARGE_INTEGER now{};
        QueryPerformanceCounter(&now);

        if (renderCb_ && frames > 0 && static_cast<size_t>(frames) <= mixBufL_.size()) {
            renderCb_(mixBufL_.data(), mixBufR_.data(), frames, sr, now.QuadPart, renderUser_);
        }
        callbackCount_.fetch_add(1, std::memory_order_relaxed);

        int64_t periodTicks = static_cast<int64_t>(static_cast<double>(freq.QuadPart) * static_cast<double>(frames) / sr);
        nextTick.QuadPart += periodTicks;
        QueryPerformanceCounter(&now);
        int64_t remainTicks = nextTick.QuadPart - now.QuadPart;
        if (remainTicks > 0) {
            DWORD ms = static_cast<DWORD>((remainTicks * 1000) / freq.QuadPart);
            if (ms > 1) Sleep(ms - 1);
            while (!mockStop_.load(std::memory_order_relaxed)) {
                QueryPerformanceCounter(&now);
                if (now.QuadPart >= nextTick.QuadPart) break;
                SwitchToThread();
            }
        } else if (-remainTicks > periodTicks * 4) {
            nextTick.QuadPart = now.QuadPart;
        }
    }
}

void AsioEngine::InternalStopAndRelease() {
    running_.store(false, std::memory_order_release);
    if (mockThread_) {
        mockStop_.store(true, std::memory_order_release);
        WaitForSingleObject(mockThread_, INFINITE);
        CloseHandle(mockThread_);
        mockThread_ = nullptr;
    }

    if (driver_) {
        if (driverStarted_) {
            driver_->lpVtbl->stop(driver_);
            driverStarted_ = false;
        }
        if (buffersCreated_) {
            driver_->lpVtbl->disposeBuffers(driver_);
            buffersCreated_ = false;
        }
        if (g_activeEngine == this) {
            g_activeEngine = nullptr;
        }
        driver_->lpVtbl->Release(driver_);
        driver_ = nullptr;
    }

    // A reset queued before Stop must not reopen a driver after it is released.
    resetRequested_.store(false, std::memory_order_release);
    callbacks_ = {};
    EnterCriticalSection(&statusCs_);
    status_.running = false;
    status_.initialized = false;
    LeaveCriticalSection(&statusCs_);
}

AsioDriverCaps AsioEngine::QueryDriverCaps(const std::string& preferredDriverName) {
    AsioDriverCaps caps{};
    auto drivers = EnumerateDrivers();
    if (drivers.empty()) {
        caps.errorMsg = "No 32-bit ASIO drivers installed.";
        return caps;
    }

    // Build candidate list matching priority rules
    std::vector<size_t> order;
    auto pushUnique = [&](size_t idx) {
        if (std::find(order.begin(), order.end(), idx) == order.end()) order.push_back(idx);
    };
    if (!preferredDriverName.empty()) {
        std::string wantLow = ToLowerStr(preferredDriverName);
        for (size_t i = 0; i < drivers.size(); ++i)
            if (ToLowerStr(drivers[i].name) == wantLow) pushUnique(i);
        for (size_t i = 0; i < drivers.size(); ++i)
            if (ToLowerStr(drivers[i].name).find(wantLow) != std::string::npos) pushUnique(i);
    } else {
        for (size_t i = 0; i < drivers.size(); ++i) {
            std::string low = ToLowerStr(drivers[i].name);
            if (!IsGenericWrapperDriver(drivers[i].name) && low.find("realtek") == std::string::npos) pushUnique(i);
        }
        for (size_t i = 0; i < drivers.size(); ++i)
            if (!IsGenericWrapperDriver(drivers[i].name)) pushUnique(i);
        for (size_t i = 0; i < drivers.size(); ++i) pushUnique(i);
    }

    HRESULT hrCom = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    HWND hwnd = CreateWindowExW(0, L"STATIC", L"OsuAsioCaps", WS_OVERLAPPED, 0, 0, 1, 1, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);

    for (size_t idx : order) {
        const auto& drv = drivers[idx];
        void* pObj = nullptr;
        HRESULT hr = CoCreateInstance(drv.clsid, nullptr, CLSCTX_INPROC_SERVER, drv.clsid, &pObj);
        if (FAILED(hr) || !pObj) {
            caps.errorMsg = "CoCreateInstance failed for " + drv.name;
            continue;
        }
        IASIOObj* asio = static_cast<IASIOObj*>(pObj);
        if (asio->lpVtbl->init(asio, hwnd)) {
            long inCh = 0, outCh = 0;
            asio->lpVtbl->getChannels(asio, &inCh, &outCh);
            long minSz = 0, maxSz = 0, prefSz = 0, gran = 0;
            asio->lpVtbl->getBufferSize(asio, &minSz, &maxSz, &prefSz, &gran);
            ASIOSampleRate sr = 44100.0;
            asio->lpVtbl->getSampleRate(asio, &sr);
            ASIOChannelInfo ci{};
            ci.channel = 0;
            ci.isInput = ASIOFalse;
            if (ReadChannelFormat(asio, ci) != ASE_OK) {
                caps.errorMsg = "Unsupported or unavailable ASIO output channel format";
                asio->lpVtbl->Release(asio);
                continue;
            }

            caps.valid = true;
            caps.driverName = drv.name;
            caps.currentSampleRate = sr;
            caps.minBufferSize = minSz;
            caps.maxBufferSize = maxSz;
            caps.preferredBufferSize = prefSz;
            caps.granularity = gran;
            caps.outputChannels = outCh;
            caps.sampleType = ci.type;
            caps.errorMsg.clear();
            asio->lpVtbl->Release(asio);
            break;
        } else {
            char errBuf[256]{};
            asio->lpVtbl->getErrorMessage(asio, errBuf);
            caps.errorMsg = drv.name + ": " + (errBuf[0] ? std::string(errBuf) : std::string("init failed"));
            asio->lpVtbl->Release(asio);
        }
    }

    if (hwnd) DestroyWindow(hwnd);
    if (SUCCEEDED(hrCom)) CoUninitialize();
    return caps;
}

void AsioEngine::OnBufferSwitch(long doubleBufferIndex, ASIOBool /*directProcess*/) {
    if (!running_.load(std::memory_order_acquire) || (doubleBufferIndex != 0 && doubleBufferIndex != 1)) {
        return;
    }

    LARGE_INTEGER tStart{};
    QueryPerformanceCounter(&tStart);

    const long frames = bufferSize_.load(std::memory_order_acquire);
    const double sr = sampleRate_.load(std::memory_order_acquire);

    if (renderCb_ && frames > 0 && static_cast<size_t>(frames) <= mixBufL_.size()) {
        renderCb_(mixBufL_.data(), mixBufR_.data(), frames, sr, tStart.QuadPart, renderUser_);
    } else if (frames > 0 && static_cast<size_t>(frames) <= mixBufL_.size()) {
        memset(mixBufL_.data(), 0, static_cast<size_t>(frames) * sizeof(float));
        memset(mixBufR_.data(), 0, static_cast<size_t>(frames) * sizeof(float));
    }

    if (bufInfos_[0].buffers[doubleBufferIndex]) {
        ConvertFloatToAsioBuffer(mixBufL_.data(), bufInfos_[0].buffers[doubleBufferIndex], frames, chanInfos_[0].type);
    }
    if (bufInfos_[1].buffers[doubleBufferIndex]) {
        ConvertFloatToAsioBuffer(mixBufR_.data(), bufInfos_[1].buffers[doubleBufferIndex], frames, chanInfos_[1].type);
    }

    if (postOutputSupported_ && driver_) {
        driver_->lpVtbl->outputReady(driver_);
    }

    callbackCount_.fetch_add(1, std::memory_order_relaxed);

    LARGE_INTEGER tEnd{};
    QueryPerformanceCounter(&tEnd);
    if (sr > 0.0 && frames > 0 && qpcInvFreq_ > 0.0) {
        double elapsedSec = static_cast<double>(tEnd.QuadPart - tStart.QuadPart) * qpcInvFreq_;
        double budgetSec = static_cast<double>(frames) / sr;
        float load = static_cast<float>((elapsedSec / budgetSec) * 100.0);
        float prev = cpuLoadPercent_.load(std::memory_order_relaxed);
        cpuLoadPercent_.store(prev * 0.85f + load * 0.15f, std::memory_order_relaxed);
    }
}

void AsioEngine::OnSampleRateDidChange(ASIOSampleRate sRate) {
    if (sRate >= 8000.0 && sRate <= 768000.0) {
        sampleRate_.store(sRate, std::memory_order_release);
    }
}

long AsioEngine::OnAsioMessage(long selector, long value, void* /*message*/, double* /*opt*/) {
    switch (selector) {
    case kAsioSelectorSupported:
        switch (value) {
        case kAsioEngineVersion:
        case kAsioResetRequest:
        case kAsioBufferSizeChange:
        case kAsioResyncRequest:
        case kAsioLatenciesChanged:
        case kAsioSupportsTimeInfo:
        case kAsioOverload:
            return 1;
        default:
            return 0;
        }
    case kAsioEngineVersion:
        return 2;
    case kAsioSupportsTimeInfo:
        return callbacks_.bufferSwitchTimeInfo ? 1 : 0;
    case kAsioResetRequest:
    case kAsioBufferSizeChange:
    case kAsioResyncRequest:
        if (!hiddenWnd_) return 0;
        if (!resetRequested_.exchange(true, std::memory_order_acq_rel) &&
            !PostMessageW(hiddenWnd_, WM_ASIO_RESET, 0, 0)) {
            resetRequested_.store(false, std::memory_order_release);
            return 0;
        }
        return 1;
    case kAsioLatenciesChanged:
        if (driver_) {
            long inLat = 0, outLat = bufferSize_.load(std::memory_order_acquire);
            if (driver_->lpVtbl->getLatencies(driver_, &inLat, &outLat) == ASE_OK) {
                inputLatency_.store(inLat, std::memory_order_release);
                outputLatency_.store(outLat, std::memory_order_release);
            }
        }
        return 1;
    case kAsioOverload:
        xrunCount_.fetch_add(1, std::memory_order_relaxed);
        return 1;
    default:
        return 0;
    }
}

void AsioEngine::ConvertFloatToAsioBuffer(const float* src, void* dst, long frames, ASIOSampleType type) {
    switch (type) {
    case ASIOSTInt32LSB: {
        int32_t* out = static_cast<int32_t*>(dst);
        for (long i = 0; i < frames; ++i) {
            out[i] = static_cast<int32_t>(ClampSample(src[i]) * 2147483647.0);
        }
        break;
    }
    case ASIOSTInt24LSB: {
        uint8_t* out = static_cast<uint8_t*>(dst);
        for (long i = 0; i < frames; ++i) {
            int32_t s = static_cast<int32_t>(ClampSample(src[i]) * 8388607.0);
            out[0] = static_cast<uint8_t>(s & 0xFF);
            out[1] = static_cast<uint8_t>((s >> 8) & 0xFF);
            out[2] = static_cast<uint8_t>((s >> 16) & 0xFF);
            out += 3;
        }
        break;
    }
    case ASIOSTInt16LSB: {
        int16_t* out = static_cast<int16_t*>(dst);
        for (long i = 0; i < frames; ++i) {
            out[i] = static_cast<int16_t>(ClampSample(src[i]) * 32767.0);
        }
        break;
    }
    case ASIOSTInt32LSB16: {
        int32_t* out = static_cast<int32_t*>(dst);
        for (long i = 0; i < frames; ++i) {
            out[i] = static_cast<int32_t>(ClampSample(src[i]) * 32767.0);
        }
        break;
    }
    case ASIOSTInt32LSB18: {
        int32_t* out = static_cast<int32_t*>(dst);
        for (long i = 0; i < frames; ++i) {
            out[i] = static_cast<int32_t>(ClampSample(src[i]) * 131071.0);
        }
        break;
    }
    case ASIOSTInt32LSB20: {
        int32_t* out = static_cast<int32_t*>(dst);
        for (long i = 0; i < frames; ++i) {
            out[i] = static_cast<int32_t>(ClampSample(src[i]) * 524287.0);
        }
        break;
    }
    case ASIOSTInt32LSB24: {
        int32_t* out = static_cast<int32_t*>(dst);
        for (long i = 0; i < frames; ++i) {
            out[i] = static_cast<int32_t>(ClampSample(src[i]) * 8388607.0);
        }
        break;
    }
    case ASIOSTFloat32LSB: {
        float* out = static_cast<float*>(dst);
        for (long i = 0; i < frames; ++i) {
            out[i] = static_cast<float>(ClampSample(src[i]));
        }
        break;
    }
    case ASIOSTFloat64LSB: {
        double* out = static_cast<double*>(dst);
        for (long i = 0; i < frames; ++i) {
            out[i] = ClampSample(src[i]);
        }
        break;
    }
    case ASIOSTInt32MSB: {
        uint32_t* out = static_cast<uint32_t*>(dst);
        for (long i = 0; i < frames; ++i) {
            int32_t s = static_cast<int32_t>(ClampSample(src[i]) * 2147483647.0);
            out[i] = Swap32(static_cast<uint32_t>(s));
        }
        break;
    }
    case ASIOSTInt24MSB: {
        uint8_t* out = static_cast<uint8_t*>(dst);
        for (long i = 0; i < frames; ++i) {
            int32_t s = static_cast<int32_t>(ClampSample(src[i]) * 8388607.0);
            out[0] = static_cast<uint8_t>((s >> 16) & 0xFF);
            out[1] = static_cast<uint8_t>((s >> 8) & 0xFF);
            out[2] = static_cast<uint8_t>(s & 0xFF);
            out += 3;
        }
        break;
    }
    case ASIOSTInt16MSB: {
        uint16_t* out = static_cast<uint16_t*>(dst);
        for (long i = 0; i < frames; ++i) {
            int16_t s = static_cast<int16_t>(ClampSample(src[i]) * 32767.0);
            out[i] = Swap16(static_cast<uint16_t>(s));
        }
        break;
    }
    case ASIOSTInt32MSB16: {
        uint32_t* out = static_cast<uint32_t*>(dst);
        for (long i = 0; i < frames; ++i) {
            int32_t s = static_cast<int32_t>(ClampSample(src[i]) * 32767.0);
            out[i] = Swap32(static_cast<uint32_t>(s));
        }
        break;
    }
    case ASIOSTInt32MSB18: {
        uint32_t* out = static_cast<uint32_t*>(dst);
        for (long i = 0; i < frames; ++i) {
            int32_t s = static_cast<int32_t>(ClampSample(src[i]) * 131071.0);
            out[i] = Swap32(static_cast<uint32_t>(s));
        }
        break;
    }
    case ASIOSTInt32MSB20: {
        uint32_t* out = static_cast<uint32_t*>(dst);
        for (long i = 0; i < frames; ++i) {
            int32_t s = static_cast<int32_t>(ClampSample(src[i]) * 524287.0);
            out[i] = Swap32(static_cast<uint32_t>(s));
        }
        break;
    }
    case ASIOSTInt32MSB24: {
        uint32_t* out = static_cast<uint32_t*>(dst);
        for (long i = 0; i < frames; ++i) {
            int32_t s = static_cast<int32_t>(ClampSample(src[i]) * 8388607.0);
            out[i] = Swap32(static_cast<uint32_t>(s));
        }
        break;
    }
    case ASIOSTFloat32MSB: {
        uint32_t* out = static_cast<uint32_t*>(dst);
        for (long i = 0; i < frames; ++i) {
            float f = static_cast<float>(ClampSample(src[i]));
            uint32_t bits = 0;
            memcpy(&bits, &f, 4);
            out[i] = Swap32(bits);
        }
        break;
    }
    case ASIOSTFloat64MSB: {
        uint64_t* out = static_cast<uint64_t*>(dst);
        for (long i = 0; i < frames; ++i) {
            double d = ClampSample(src[i]);
            uint64_t bits = 0;
            memcpy(&bits, &d, 8);
            out[i] = Swap64(bits);
        }
        break;
    }
    default:
        return;
    }
}

} // namespace osuasio
