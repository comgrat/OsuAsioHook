#include "bass_hooks.h"
#include <cstring>
#include <windows.h>

BOOL WINAPI DllMain(HINSTANCE hinstDLL, DWORD fdwReason, LPVOID lpvReserved) {
    if (fdwReason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hinstDLL);
        osuasio::HookController::Instance().OnProcessAttach(hinstDLL);
    } else if (fdwReason == DLL_PROCESS_DETACH) {
        osuasio::HookController::Instance().OnProcessDetach(lpvReserved != nullptr);
    }
    return TRUE;
}

// Exported C diagnostics / control functions (usable by test harness & standalone UI)
extern "C" {

__declspec(dllexport) uint32_t WINAPI OsuAsio_GetHookedBassCount() {
    return osuasio::HookController::Instance().HookedBassCount();
}

__declspec(dllexport) uint32_t WINAPI OsuAsio_GetHookedBassFxCount() {
    return osuasio::HookController::Instance().HookedBassFxCount();
}

__declspec(dllexport) BOOL WINAPI OsuAsio_IsAsioRunning() {
    return osuasio::HookController::Instance().Asio().IsRunning() ? TRUE : FALSE;
}

__declspec(dllexport) void WINAPI OsuAsio_TriggerTestTone() {
    osuasio::HookController::Instance().Mixer().TriggerTestTone();
}

__declspec(dllexport) void WINAPI OsuAsio_OpenControlPanel() {
    osuasio::HookController::Instance().Asio().OpenControlPanel();
}

__declspec(dllexport) BOOL WINAPI OsuAsio_ProbeDriver(
    const char* driverName,
    int32_t reqSampleRate,
    int32_t reqBufferSize,
    double* outSampleRate,
    int32_t* outBufferSize,
    int32_t* outLatencySamples,
    int32_t* outSampleType,
    char* outActiveName,
    int32_t outActiveNameLen,
    char* outErrMsg,
    int32_t outErrMsgLen) {

    osuasio::AsioEngine eng;
    osuasio::AsioEngineConfig cfg;
    if (driverName) cfg.preferredDriverName = driverName;
    cfg.preferredSampleRate = reqSampleRate;
    cfg.preferredBufferSize = reqBufferSize;

    bool ok = eng.Start(cfg, nullptr, nullptr);
    if (ok) {
        Sleep(80); // Let a few real ASIO callbacks run to verify streaming stability
    }
    osuasio::AsioStatus st = eng.GetStatus();
    if (outSampleRate) *outSampleRate = st.sampleRate;
    if (outBufferSize) *outBufferSize = st.bufferSize;
    if (outLatencySamples) *outLatencySamples = st.outputLatency;
    if (outSampleType) *outSampleType = st.sampleType;
    if (outActiveName && outActiveNameLen > 0) {
        strncpy(outActiveName, st.activeDriverName.c_str(), static_cast<size_t>(outActiveNameLen - 1));
        outActiveName[outActiveNameLen - 1] = '\0';
    }
    if (outErrMsg && outErrMsgLen > 0) {
        strncpy(outErrMsg, st.lastErrorMsg.c_str(), static_cast<size_t>(outErrMsgLen - 1));
        outErrMsg[outErrMsgLen - 1] = '\0';
    }
    eng.Stop();
    return ok ? TRUE : FALSE;
}

__declspec(dllexport) BOOL WINAPI OsuAsio_StandaloneTestChime(
    const char* driverName,
    int32_t reqSampleRate,
    int32_t reqBufferSize,
    double* outSampleRate,
    int32_t* outBufferSize,
    int32_t* outLatencySamples,
    int32_t* outSampleType,
    char* outActiveName,
    int32_t outActiveNameLen,
    char* outErrMsg,
    int32_t outErrMsgLen) {

    osuasio::AsioEngine eng;
    osuasio::MixerEngine mixer;
    osuasio::AsioEngineConfig cfg;
    if (driverName) cfg.preferredDriverName = driverName;
    cfg.preferredSampleRate = reqSampleRate;
    cfg.preferredBufferSize = reqBufferSize;

    struct Ctx {
        osuasio::AsioEngine* eng;
        osuasio::MixerEngine* mixer;
    } ctx{&eng, &mixer};

    auto cb = [](float* outL, float* outR, long frames, double sr, int64_t qpc, void* user) {
        Ctx* c = static_cast<Ctx*>(user);
        c->mixer->Render(outL, outR, frames, sr, qpc, c->eng->GetOutputLatencySamples());
    };

    mixer.TriggerTestTone();
    bool ok = eng.Start(cfg, cb, &ctx);
    if (ok) {
        Sleep(460);
    }
    osuasio::AsioStatus st = eng.GetStatus();
    if (outSampleRate) *outSampleRate = st.sampleRate;
    if (outBufferSize) *outBufferSize = st.bufferSize;
    if (outLatencySamples) *outLatencySamples = st.outputLatency;
    if (outSampleType) *outSampleType = st.sampleType;
    if (outActiveName && outActiveNameLen > 0) {
        strncpy(outActiveName, st.activeDriverName.c_str(), static_cast<size_t>(outActiveNameLen - 1));
        outActiveName[outActiveNameLen - 1] = '\0';
    }
    if (outErrMsg && outErrMsgLen > 0) {
        strncpy(outErrMsg, st.lastErrorMsg.c_str(), static_cast<size_t>(outErrMsgLen - 1));
        outErrMsg[outErrMsgLen - 1] = '\0';
    }
    eng.Stop();
    return ok ? TRUE : FALSE;
}

__declspec(dllexport) BOOL WINAPI OsuAsio_StandaloneControlPanel(const char* driverName) {
    osuasio::AsioEngine eng;
    osuasio::AsioEngineConfig cfg;
    if (driverName) cfg.preferredDriverName = driverName;
    if (!eng.Start(cfg, nullptr, nullptr)) return FALSE;
    return eng.OpenControlPanel() ? TRUE : FALSE;
}

__declspec(dllexport) BOOL WINAPI OsuAsio_QueryDriverCaps(
    const char* driverName,
    double* outSampleRate,
    int32_t* outMinBuf,
    int32_t* outMaxBuf,
    int32_t* outPrefBuf,
    int32_t* outGranularity,
    int32_t* outChannels,
    int32_t* outSampleType,
    char* outActiveName,
    int32_t outActiveNameLen,
    char* outErrMsg,
    int32_t outErrMsgLen) {

    osuasio::AsioDriverCaps caps = osuasio::AsioEngine::QueryDriverCaps(driverName ? driverName : "");
    if (outSampleRate) *outSampleRate = caps.currentSampleRate;
    if (outMinBuf) *outMinBuf = caps.minBufferSize;
    if (outMaxBuf) *outMaxBuf = caps.maxBufferSize;
    if (outPrefBuf) *outPrefBuf = caps.preferredBufferSize;
    if (outGranularity) *outGranularity = caps.granularity;
    if (outChannels) *outChannels = caps.outputChannels;
    if (outSampleType) *outSampleType = caps.sampleType;
    if (outActiveName && outActiveNameLen > 0) {
        strncpy(outActiveName, caps.driverName.c_str(), static_cast<size_t>(outActiveNameLen - 1));
        outActiveName[outActiveNameLen - 1] = '\0';
    }
    if (outErrMsg && outErrMsgLen > 0) {
        strncpy(outErrMsg, caps.errorMsg.c_str(), static_cast<size_t>(outErrMsgLen - 1));
        outErrMsg[outErrMsgLen - 1] = '\0';
    }
    return caps.valid ? TRUE : FALSE;
}

} // extern "C"
