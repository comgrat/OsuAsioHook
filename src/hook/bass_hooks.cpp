#include "bass_hooks.h"
#include "x86_detour.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <type_traits>

namespace osuasio {

namespace {

static thread_local int tls_virtualError = -999; // -999 => delegate to real BASS_ErrorGetCode

static inline void ClearVirtualError() { tls_virtualError = -999; }
static inline void SetVirtualError(int err) {
    // In split mode the next call may be a completely unhooked BASS export.
    // Never hide its error behind a previous successful virtual voice operation.
    if (err == BASS_OK && HookController::Instance().NativeMusic()) ClearVirtualError();
    else tls_virtualError = err;
}

// Detour slots
struct HookTable {
    x86hook::Detour Init;
    x86hook::Detour Free;
    x86hook::Detour GetDevice;
    x86hook::Detour SetDevice;
    x86hook::Detour GetDeviceInfo;
    x86hook::Detour GetInfo;
    x86hook::Detour SetConfig;
    x86hook::Detour GetConfig;
    x86hook::Detour ErrorGetCode;
    x86hook::Detour Start;
    x86hook::Detour Stop;
    x86hook::Detour Pause;
    x86hook::Detour IsStarted;
    x86hook::Detour GetVolume;
    x86hook::Detour SetVolume;

    x86hook::Detour StreamCreate;
    x86hook::Detour StreamCreateFile;
    x86hook::Detour StreamCreateFileUser;
    x86hook::Detour StreamFree;

    x86hook::Detour SampleLoad;
    x86hook::Detour SampleCreate;
    x86hook::Detour SampleSetData;
    x86hook::Detour SampleFree;
    x86hook::Detour SampleGetChannel;
    x86hook::Detour SampleStop;

    x86hook::Detour ChannelPlay;
    x86hook::Detour ChannelPause;
    x86hook::Detour ChannelStop;
    x86hook::Detour ChannelIsActive;
    x86hook::Detour ChannelGetPosition;
    x86hook::Detour ChannelSetPosition;
    x86hook::Detour ChannelGetLength;
    x86hook::Detour ChannelBytes2Seconds;
    x86hook::Detour ChannelSeconds2Bytes;
    x86hook::Detour ChannelSetAttribute;
    x86hook::Detour ChannelGetAttribute;
    x86hook::Detour ChannelSlideAttribute;
    x86hook::Detour ChannelIsSliding;
    x86hook::Detour ChannelGetData;
    x86hook::Detour ChannelGetLevel;
    x86hook::Detour ChannelGetLevelEx;
    x86hook::Detour ChannelGetInfo;
    x86hook::Detour ChannelFlags;
    x86hook::Detour ChannelSetDevice;
    x86hook::Detour ChannelGetDevice;

    x86hook::Detour FX_TempoCreate;
    x86hook::Detour FX_ReverseCreate;

    x86hook::Detour LoadLibraryExW;
    x86hook::Detour LoadLibraryW;
};

static HookTable g_detours{};

typedef HMODULE(WINAPI* PFN_LoadLibraryExW)(LPCWSTR, HANDLE, DWORD);
typedef HMODULE(WINAPI* PFN_LoadLibraryW)(LPCWSTR);
static PFN_LoadLibraryExW g_origLoadLibraryExW = nullptr;
static PFN_LoadLibraryW g_origLoadLibraryW = nullptr;

static bool EndsWithIgnoreCaseW(const wchar_t* str, const wchar_t* suffix) {
    if (!str || !suffix) return false;
    size_t slen = wcslen(str);
    size_t flen = wcslen(suffix);
    if (slen < flen) return false;
    const wchar_t* p = str + (slen - flen);
    if (slen > flen) {
        wchar_t prev = *(p - 1);
        if (prev != L'\\' && prev != L'/' && prev != L':') return false;
    }
    return _wcsicmp(p, suffix) == 0;
}

static void CheckAndHookLoadedModule(LPCWSTR libName, HMODULE hMod, DWORD flags) {
    if (!hMod || !libName) return;
    if (flags & (LOAD_LIBRARY_AS_DATAFILE | LOAD_LIBRARY_AS_DATAFILE_EXCLUSIVE | LOAD_LIBRARY_AS_IMAGE_RESOURCE)) {
        return;
    }
    if (EndsWithIgnoreCaseW(libName, L"bass.dll")) {
        HookController::Instance().TryHookBassModule(hMod);
    } else if (EndsWithIgnoreCaseW(libName, L"bass_fx.dll")) {
        HookController::Instance().TryHookBassFxModule(hMod);
    }
}

static HMODULE WINAPI Hook_LoadLibraryExW(LPCWSTR lpLibFileName, HANDLE hFile, DWORD dwFlags) {
    HMODULE hMod = g_origLoadLibraryExW(lpLibFileName, hFile, dwFlags);
    CheckAndHookLoadedModule(lpLibFileName, hMod, dwFlags);
    return hMod;
}

static HMODULE WINAPI Hook_LoadLibraryW(LPCWSTR lpLibFileName) {
    HMODULE hMod = g_origLoadLibraryW(lpLibFileName);
    CheckAndHookLoadedModule(lpLibFileName, hMod, 0);
    return hMod;
}

// ============================================================================
// Hooked BASS 2.4.15 & BASS_FX 2.4 Exports
// ============================================================================

static BOOL WINAPI Hook_BASS_Init(int device, DWORD freq, DWORD flags, HWND win, const void* dsguid) {
    auto& ctl = HookController::Instance();
    if (tls_internalBassDepth > 0) return ctl.RealBass().Init(device, freq, flags, win, dsguid);
    if (ctl.NativeMusic()) return ctl.NativeInit(device, freq, flags, win, dsguid);
    return ctl.VirtualInit(device, freq, flags, win, dsguid);
}

static BOOL WINAPI Hook_BASS_Free(void) {
    auto& ctl = HookController::Instance();
    if (tls_internalBassDepth > 0) return ctl.RealBass().Free();
    if (ctl.NativeMusic()) return ctl.NativeFree();
    return ctl.VirtualFree();
}

static DWORD WINAPI Hook_BASS_GetDevice(void) {
    auto& ctl = HookController::Instance();
    if (tls_internalBassDepth > 0) return ctl.RealBass().GetDevice();
    return ctl.VirtualGetDevice();
}

static BOOL WINAPI Hook_BASS_SetDevice(DWORD device) {
    auto& ctl = HookController::Instance();
    if (tls_internalBassDepth > 0) return ctl.RealBass().SetDevice(device);
    return ctl.VirtualSetDevice(device);
}

static BOOL WINAPI Hook_BASS_GetDeviceInfo(DWORD device, BASS_DEVICEINFO* info) {
    auto& ctl = HookController::Instance();
    if (tls_internalBassDepth > 0) return ctl.RealBass().GetDeviceInfo(device, info);
    return ctl.VirtualGetDeviceInfo(device, info);
}

static BOOL WINAPI Hook_BASS_GetInfo(BASS_INFO* info) {
    auto& ctl = HookController::Instance();
    if (tls_internalBassDepth > 0) return ctl.RealBass().GetInfo(info);
    return ctl.VirtualGetInfo(info);
}

static BOOL WINAPI Hook_BASS_SetConfig(DWORD option, DWORD value) {
    auto& ctl = HookController::Instance();
    if (tls_internalBassDepth > 0) return ctl.RealBass().SetConfig(option, value);
    ClearVirtualError();

    ScopedInternalBassCall guard;
    if (!ctl.RealBass().SetConfig(option, value)) return FALSE;
    if (option == BASS_CONFIG_GVOL_SAMPLE) {
        float v = static_cast<float>(std::min<DWORD>(value, 10000)) / 10000.0f;
        ctl.Mixer().Settings().bassGVolSample.store(v, std::memory_order_release);
    } else if (option == BASS_CONFIG_GVOL_STREAM) {
        float v = static_cast<float>(std::min<DWORD>(value, 10000)) / 10000.0f;
        ctl.Mixer().Settings().bassGVolStream.store(v, std::memory_order_release);
    }
    return TRUE;
}

static DWORD WINAPI Hook_BASS_GetConfig(DWORD option) {
    auto& ctl = HookController::Instance();
    if (tls_internalBassDepth > 0) return ctl.RealBass().GetConfig(option);
    ClearVirtualError();
    ScopedInternalBassCall guard;
    return ctl.RealBass().GetConfig(option);
}

static int WINAPI Hook_BASS_ErrorGetCode(void) {
    auto& ctl = HookController::Instance();
    if (tls_internalBassDepth > 0) return ctl.RealBass().ErrorGetCode();
    if (tls_virtualError != -999) {
        int e = tls_virtualError;
        tls_virtualError = -999;
        return e;
    }
    ScopedInternalBassCall guard;
    return ctl.RealBass().ErrorGetCode();
}

// Mirror transport changes to the sample mixer only if the native device accepted them.
static BOOL ControlDevice(HookController& ctl, BOOL (WINAPI *operation)()) {
    if (ctl.NativeMusic()) {
        ClearVirtualError();
        ScopedInternalBassCall guard;
        return operation();
    }
    if (!ctl.IsBassInitialized()) { SetVirtualError(BASS_ERROR_INIT); return FALSE; }
    SetVirtualError(BASS_OK);
    return TRUE;
}

static BOOL WINAPI Hook_BASS_Start(void) {
    auto& ctl = HookController::Instance();
    if (tls_internalBassDepth > 0) return ctl.RealBass().Start();
    if (!ControlDevice(ctl, ctl.RealBass().Start)) return FALSE;
    ctl.Mixer().SetGlobalPaused(false);
    return TRUE;
}

static BOOL WINAPI Hook_BASS_Stop(void) {
    auto& ctl = HookController::Instance();
    if (tls_internalBassDepth > 0) return ctl.RealBass().Stop();
    if (!ControlDevice(ctl, ctl.RealBass().Stop)) return FALSE;
    ctl.Mixer().StopAllChannels();
    return TRUE;
}

static BOOL WINAPI Hook_BASS_Pause(void) {
    auto& ctl = HookController::Instance();
    if (tls_internalBassDepth > 0) return ctl.RealBass().Pause();
    if (!ControlDevice(ctl, ctl.RealBass().Pause)) return FALSE;
    ctl.Mixer().SetGlobalPaused(true);
    return TRUE;
}

static BOOL WINAPI Hook_BASS_IsStarted(void) {
    auto& ctl = HookController::Instance();
    if (tls_internalBassDepth > 0) return ctl.RealBass().IsStarted();
    return (ctl.IsBassInitialized() && !ctl.Mixer().IsGlobalPaused()) ? TRUE : FALSE;
}

static float WINAPI Hook_BASS_GetVolume(void) {
    auto& ctl = HookController::Instance();
    if (tls_internalBassDepth > 0) return ctl.RealBass().GetVolume();
    return ctl.Mixer().Settings().bassGlobalVolume.load(std::memory_order_acquire);
}

static BOOL WINAPI Hook_BASS_SetVolume(float volume) {
    auto& ctl = HookController::Instance();
    if (tls_internalBassDepth > 0) return ctl.RealBass().SetVolume(volume);
    if (!std::isfinite(volume)) { SetVirtualError(BASS_ERROR_ILLPARAM); return FALSE; }
    if (ctl.NativeMusic()) {
        ClearVirtualError();
        ScopedInternalBassCall guard;
        if (!ctl.RealBass().SetVolume(volume)) return FALSE;
    }
    if (volume < 0.0f) volume = 0.0f;
    if (volume > 1.0f) volume = 1.0f;
    ctl.Mixer().Settings().bassGlobalVolume.store(volume, std::memory_order_release);
    SetVirtualError(BASS_OK);
    return TRUE;
}

// --- Stream creation & destruction ---

static HSTREAM RegisterPlaybackStream(HSTREAM h, DWORD flags, bool tempo, bool reverse, HSTREAM source) {
    if (!h || (flags & BASS_STREAM_DECODE)) return h;
    auto& ctl = HookController::Instance();
    if (ctl.Mixer().RegisterMusicStream(h, flags, tempo, reverse, source)) return h;
    ScopedInternalBassCall guard;
    ctl.RealBass().StreamFree(h);
    SetVirtualError(BASS_ERROR_NOCHAN);
    return 0;
}

static HSTREAM WINAPI Hook_BASS_StreamCreate(DWORD freq, DWORD chans, DWORD flags, STREAMPROC proc, void* user) {
    auto& ctl = HookController::Instance();
    if (tls_internalBassDepth > 0) return ctl.RealBass().StreamCreate(freq, chans, flags, proc, user);
    ClearVirtualError();

    const bool userDecode = (flags & BASS_STREAM_DECODE) != 0;
    DWORD realFlags = userDecode ? flags : (flags | BASS_STREAM_DECODE);
    HSTREAM h = 0;
    {
        ScopedInternalBassCall guard;
        h = ctl.RealBass().StreamCreate(freq, chans, realFlags, proc, user);
    }
    return RegisterPlaybackStream(h, flags, false, false, 0);
}

static HSTREAM WINAPI Hook_BASS_StreamCreateFile(BOOL mem, const void* file, QWORD offset, QWORD length, DWORD flags) {
    auto& ctl = HookController::Instance();
    if (tls_internalBassDepth > 0) return ctl.RealBass().StreamCreateFile(mem, file, offset, length, flags);
    ClearVirtualError();

    // BassTags / metadata scanners pass BASS_STREAM_DECODE — pass straight through untouched!
    const bool userDecode = (flags & BASS_STREAM_DECODE) != 0;
    DWORD realFlags = userDecode ? flags : (flags | BASS_STREAM_DECODE);
    HSTREAM h = 0;
    {
        ScopedInternalBassCall guard;
        h = ctl.RealBass().StreamCreateFile(mem, file, offset, length, realFlags);
    }
    return RegisterPlaybackStream(h, flags, false, false, 0);
}

static HSTREAM WINAPI Hook_BASS_StreamCreateFileUser(DWORD system, DWORD flags, const BASS_FILEPROCS* procs, void* user) {
    auto& ctl = HookController::Instance();
    if (tls_internalBassDepth > 0) return ctl.RealBass().StreamCreateFileUser(system, flags, procs, user);
    ClearVirtualError();

    // Gameplay tracks pass 0x220000 (DECODE|PRESCAN) and are then wrapped by BASS_FX_TempoCreate / ReverseCreate.
    // Preview tracks pass flags=0 (non-DECODE) and are played directly!
    const bool userDecode = (flags & BASS_STREAM_DECODE) != 0;
    DWORD realFlags = userDecode ? flags : (flags | BASS_STREAM_DECODE);
    HSTREAM h = 0;
    {
        ScopedInternalBassCall guard;
        h = ctl.RealBass().StreamCreateFileUser(system, realFlags, procs, user);
    }
    return RegisterPlaybackStream(h, flags, false, false, 0);
}

static BOOL WINAPI Hook_BASS_StreamFree(HSTREAM handle) {
    auto& ctl = HookController::Instance();
    if (tls_internalBassDepth > 0) return ctl.RealBass().StreamFree(handle);
    ClearVirtualError();

    if (ctl.Mixer().IsManagedStream(handle)) {
        ctl.Mixer().UnregisterMusicStream(handle);
    }
    ScopedInternalBassCall guard;
    return ctl.RealBass().StreamFree(handle);
}

static HSTREAM WINAPI Hook_BASS_FX_TempoCreate(DWORD chan, DWORD flags) {
    auto& ctl = HookController::Instance();
    if (tls_internalBassDepth > 0) return ctl.RealBass().FX_TempoCreate(chan, flags);
    ClearVirtualError();

    const bool userDecode = (flags & BASS_STREAM_DECODE) != 0;
    DWORD realFlags = userDecode ? flags : (flags | BASS_STREAM_DECODE);
    HSTREAM h = 0;
    {
        ScopedInternalBassCall guard;
        h = ctl.RealBass().FX_TempoCreate(chan, realFlags);
    }
    return RegisterPlaybackStream(h, flags, true, false, chan);
}

static HSTREAM WINAPI Hook_BASS_FX_ReverseCreate(DWORD chan, float dec_block, DWORD flags) {
    auto& ctl = HookController::Instance();
    if (tls_internalBassDepth > 0) return ctl.RealBass().FX_ReverseCreate(chan, dec_block, flags);
    ClearVirtualError();

    const bool userDecode = (flags & BASS_STREAM_DECODE) != 0;
    DWORD realFlags = userDecode ? flags : (flags | BASS_STREAM_DECODE);
    HSTREAM h = 0;
    {
        ScopedInternalBassCall guard;
        h = ctl.RealBass().FX_ReverseCreate(chan, dec_block, realFlags);
    }
    return RegisterPlaybackStream(h, flags, false, true, chan);
}

// --- Samples ---

static HSAMPLE WINAPI Hook_BASS_SampleLoad(BOOL mem, const void* file, QWORD offset, DWORD length, DWORD max, DWORD flags) {
    auto& ctl = HookController::Instance();
    if (tls_internalBassDepth > 0) return ctl.RealBass().SampleLoad(mem, file, offset, length, max, flags);
    ClearVirtualError();

    HSAMPLE h = 0;
    {
        ScopedInternalBassCall guard;
        h = ctl.RealBass().SampleLoad(mem, file, offset, length, max, flags);
    }
    if (h && ctl.UseAsioSamples()) {
        ctl.Mixer().RegisterOrUpdateSample(h);
    }
    return h;
}

static HSAMPLE WINAPI Hook_BASS_SampleCreate(DWORD length, DWORD freq, DWORD chans, DWORD max, DWORD flags) {
    auto& ctl = HookController::Instance();
    if (tls_internalBassDepth > 0) return ctl.RealBass().SampleCreate(length, freq, chans, max, flags);
    ClearVirtualError();

    HSAMPLE h = 0;
    {
        ScopedInternalBassCall guard;
        h = ctl.RealBass().SampleCreate(length, freq, chans, max, flags);
    }
    if (h && ctl.UseAsioSamples()) {
        ctl.Mixer().RegisterOrUpdateSample(h);
    }
    return h;
}

static BOOL WINAPI Hook_BASS_SampleSetData(HSAMPLE handle, const void* buffer) {
    auto& ctl = HookController::Instance();
    if (tls_internalBassDepth > 0) return ctl.RealBass().SampleSetData(handle, buffer);
    ClearVirtualError();

    BOOL ok = FALSE;
    {
        ScopedInternalBassCall guard;
        ok = ctl.RealBass().SampleSetData(handle, buffer);
    }
    if (ok) {
        if (ctl.UseAsioSamples()) ctl.Mixer().RegisterOrUpdateSample(handle);
        else ctl.Mixer().UnregisterSample(handle);
    }
    return ok;
}

static BOOL WINAPI Hook_BASS_SampleFree(HSAMPLE handle) {
    auto& ctl = HookController::Instance();
    if (tls_internalBassDepth > 0) return ctl.RealBass().SampleFree(handle);
    ClearVirtualError();

    ctl.Mixer().UnregisterSample(handle);
    ScopedInternalBassCall guard;
    return ctl.RealBass().SampleFree(handle);
}

static HCHANNEL WINAPI Hook_BASS_SampleGetChannel(HSAMPLE handle, BOOL onlynew) {
    auto& ctl = HookController::Instance();
    if (tls_internalBassDepth > 0) return ctl.RealBass().SampleGetChannel(handle, onlynew);
    // Preserve hitsounds if the selected ASIO driver cannot share the BASS device.
    if (!ctl.UseAsioSamples()) {
        ClearVirtualError();
        ScopedInternalBassCall guard;
        return ctl.RealBass().SampleGetChannel(handle, onlynew);
    }

    HCHANNEL ch = ctl.Mixer().AcquireSampleChannel(handle, onlynew);
    if (!ch) {
        SetVirtualError(BASS_ERROR_HANDLE);
        return 0;
    }
    SetVirtualError(BASS_OK);
    return ch;
}

static BOOL WINAPI Hook_BASS_SampleStop(HSAMPLE handle) {
    auto& ctl = HookController::Instance();
    if (tls_internalBassDepth > 0) return ctl.RealBass().SampleStop(handle);
    ctl.Mixer().StopSampleVoices(handle);
    if (ctl.NativeMusic()) {
        // A native voice may still be playing from before hot-attach or ASIO recovery.
        ClearVirtualError();
        ScopedInternalBassCall guard;
        return ctl.RealBass().SampleStop(handle);
    }
    SetVirtualError(BASS_OK);
    return TRUE;
}

// --- Channel operations ---

static BOOL WINAPI Hook_BASS_ChannelPlay(DWORD handle, BOOL restart) {
    auto& ctl = HookController::Instance();
    if (tls_internalBassDepth > 0) return ctl.RealBass().ChannelPlay(handle, restart);

    if (MixerEngine::IsVirtualSampleChannel(handle)) {
        BOOL ok = ctl.Mixer().SampleChannelPlay(handle, restart);
        SetVirtualError(ok ? BASS_OK : BASS_ERROR_HANDLE);
        return ok;
    }
    if (ctl.Mixer().IsManagedStream(handle)) {
        BOOL ok = ctl.Mixer().StreamPlay(handle, restart);
        SetVirtualError(ok ? BASS_OK : BASS_ERROR_HANDLE);
        return ok;
    }
    ClearVirtualError();
    ScopedInternalBassCall guard;
    return ctl.RealBass().ChannelPlay(handle, restart);
}

static BOOL WINAPI Hook_BASS_ChannelPause(DWORD handle) {
    auto& ctl = HookController::Instance();
    if (tls_internalBassDepth > 0) return ctl.RealBass().ChannelPause(handle);

    if (MixerEngine::IsVirtualSampleChannel(handle)) {
        BOOL ok = ctl.Mixer().SampleChannelPause(handle);
        SetVirtualError(ok ? BASS_OK : BASS_ERROR_NOPLAY);
        return ok;
    }
    if (ctl.Mixer().IsManagedStream(handle)) {
        BOOL ok = ctl.Mixer().StreamPause(handle);
        SetVirtualError(ok ? BASS_OK : BASS_ERROR_NOPLAY);
        return ok;
    }
    ClearVirtualError();
    ScopedInternalBassCall guard;
    return ctl.RealBass().ChannelPause(handle);
}

static BOOL WINAPI Hook_BASS_ChannelStop(DWORD handle) {
    auto& ctl = HookController::Instance();
    if (tls_internalBassDepth > 0) return ctl.RealBass().ChannelStop(handle);

    if (MixerEngine::IsVirtualSampleChannel(handle)) {
        BOOL ok = ctl.Mixer().SampleChannelStop(handle);
        SetVirtualError(ok ? BASS_OK : BASS_ERROR_HANDLE);
        return ok;
    }
    if (ctl.Mixer().IsManagedStream(handle)) {
        BOOL ok = ctl.Mixer().StreamStop(handle);
        SetVirtualError(ok ? BASS_OK : BASS_ERROR_HANDLE);
        return ok;
    }
    ClearVirtualError();
    ScopedInternalBassCall guard;
    return ctl.RealBass().ChannelStop(handle);
}

static DWORD WINAPI Hook_BASS_ChannelIsActive(DWORD handle) {
    auto& ctl = HookController::Instance();
    if (tls_internalBassDepth > 0) return ctl.RealBass().ChannelIsActive(handle);

    if (MixerEngine::IsVirtualSampleChannel(handle)) {
        SetVirtualError(ctl.Mixer().HasSampleChannel(handle) ? BASS_OK : BASS_ERROR_HANDLE);
        return ctl.Mixer().SampleChannelIsActive(handle);
    }
    if (ctl.Mixer().IsManagedStream(handle)) {
        SetVirtualError(BASS_OK);
        return ctl.Mixer().StreamIsActive(handle);
    }
    ClearVirtualError();
    ScopedInternalBassCall guard;
    return ctl.RealBass().ChannelIsActive(handle);
}

static QWORD WINAPI Hook_BASS_ChannelGetPosition(DWORD handle, DWORD mode) {
    auto& ctl = HookController::Instance();
    if (tls_internalBassDepth > 0) return ctl.RealBass().ChannelGetPosition(handle, mode);

    if (MixerEngine::IsVirtualSampleChannel(handle)) {
        QWORD pos = ctl.Mixer().SampleChannelGetPosition(handle, mode);
        SetVirtualError(pos != static_cast<QWORD>(-1) ? BASS_OK : BASS_ERROR_HANDLE);
        return pos;
    }
    if (ctl.Mixer().IsManagedStream(handle)) {
        QWORD pos = ctl.Mixer().StreamGetPosition(handle, mode);
        SetVirtualError(pos != static_cast<QWORD>(-1) ? BASS_OK : BASS_ERROR_HANDLE);
        return pos;
    }
    ClearVirtualError();
    ScopedInternalBassCall guard;
    return ctl.RealBass().ChannelGetPosition(handle, mode);
}

static BOOL WINAPI Hook_BASS_ChannelSetPosition(DWORD handle, QWORD pos, DWORD mode) {
    auto& ctl = HookController::Instance();
    if (tls_internalBassDepth > 0) return ctl.RealBass().ChannelSetPosition(handle, pos, mode);

    if (MixerEngine::IsVirtualSampleChannel(handle)) {
        BOOL ok = ctl.Mixer().SampleChannelSetPosition(handle, pos, mode);
        SetVirtualError(ok ? BASS_OK : BASS_ERROR_HANDLE);
        return ok;
    }
    if (ctl.Mixer().IsManagedStream(handle)) {
        BOOL ok = ctl.Mixer().StreamSetPosition(handle, pos, mode);
        SetVirtualError(ok ? BASS_OK : BASS_ERROR_POSITION);
        return ok;
    }
    ClearVirtualError();
    ScopedInternalBassCall guard;
    return ctl.RealBass().ChannelSetPosition(handle, pos, mode);
}

static QWORD WINAPI Hook_BASS_ChannelGetLength(DWORD handle, DWORD mode) {
    auto& ctl = HookController::Instance();
    if (tls_internalBassDepth > 0) return ctl.RealBass().ChannelGetLength(handle, mode);

    if (MixerEngine::IsVirtualSampleChannel(handle)) {
        QWORD len = ctl.Mixer().SampleChannelGetLength(handle, mode);
        SetVirtualError(len != static_cast<QWORD>(-1) ? BASS_OK : BASS_ERROR_HANDLE);
        return len;
    }
    ClearVirtualError();
    ScopedInternalBassCall guard;
    return ctl.RealBass().ChannelGetLength(handle, mode);
}

static double WINAPI Hook_BASS_ChannelBytes2Seconds(DWORD handle, QWORD pos) {
    auto& ctl = HookController::Instance();
    if (tls_internalBassDepth > 0) return ctl.RealBass().ChannelBytes2Seconds(handle, pos);

    if (MixerEngine::IsVirtualSampleChannel(handle)) {
        return ctl.Mixer().SampleChannelBytes2Seconds(handle, pos);
    }
    ClearVirtualError();
    ScopedInternalBassCall guard;
    return ctl.RealBass().ChannelBytes2Seconds(handle, pos);
}

static QWORD WINAPI Hook_BASS_ChannelSeconds2Bytes(DWORD handle, double pos) {
    auto& ctl = HookController::Instance();
    if (tls_internalBassDepth > 0) return ctl.RealBass().ChannelSeconds2Bytes(handle, pos);

    if (MixerEngine::IsVirtualSampleChannel(handle)) {
        return ctl.Mixer().SampleChannelSeconds2Bytes(handle, pos);
    }
    ClearVirtualError();
    ScopedInternalBassCall guard;
    return ctl.RealBass().ChannelSeconds2Bytes(handle, pos);
}

static BOOL WINAPI Hook_BASS_ChannelSetAttribute(DWORD handle, DWORD attrib, float value) {
    auto& ctl = HookController::Instance();
    if (tls_internalBassDepth > 0) return ctl.RealBass().ChannelSetAttribute(handle, attrib, value);
    if (!std::isfinite(value)) { SetVirtualError(BASS_ERROR_ILLPARAM); return FALSE; }

    if (MixerEngine::IsVirtualSampleChannel(handle)) {
        BOOL ok = ctl.Mixer().SampleChannelSetAttribute(handle, attrib, value);
        SetVirtualError(ok ? BASS_OK : BASS_ERROR_HANDLE);
        return ok;
    }
    if (ctl.Mixer().IsManagedStream(handle)) {
        BOOL ok = ctl.Mixer().StreamSetAttribute(handle, attrib, value);
        SetVirtualError(ok ? BASS_OK : BASS_ERROR_ILLTYPE);
        return ok;
    }
    ClearVirtualError();
    ScopedInternalBassCall guard;
    return ctl.RealBass().ChannelSetAttribute(handle, attrib, value);
}

static BOOL WINAPI Hook_BASS_ChannelGetAttribute(DWORD handle, DWORD attrib, float* value) {
    auto& ctl = HookController::Instance();
    if (tls_internalBassDepth > 0) return ctl.RealBass().ChannelGetAttribute(handle, attrib, value);

    if (MixerEngine::IsVirtualSampleChannel(handle)) {
        BOOL ok = ctl.Mixer().SampleChannelGetAttribute(handle, attrib, value);
        SetVirtualError(ok ? BASS_OK : BASS_ERROR_HANDLE);
        return ok;
    }
    if (ctl.Mixer().IsManagedStream(handle)) {
        BOOL ok = ctl.Mixer().StreamGetAttribute(handle, attrib, value);
        SetVirtualError(ok ? BASS_OK : BASS_ERROR_ILLTYPE);
        return ok;
    }
    ClearVirtualError();
    ScopedInternalBassCall guard;
    return ctl.RealBass().ChannelGetAttribute(handle, attrib, value);
}

static BOOL WINAPI Hook_BASS_ChannelSlideAttribute(DWORD handle, DWORD attrib, float value, DWORD time) {
    auto& ctl = HookController::Instance();
    if (tls_internalBassDepth > 0) return ctl.RealBass().ChannelSlideAttribute(handle, attrib, value, time);
    if (!std::isfinite(value)) { SetVirtualError(BASS_ERROR_ILLPARAM); return FALSE; }

    if (MixerEngine::IsVirtualSampleChannel(handle)) {
        BOOL ok = ctl.Mixer().SampleChannelSlideAttribute(handle, attrib, value, time);
        SetVirtualError(ok ? BASS_OK : BASS_ERROR_HANDLE);
        return ok;
    }
    if (ctl.Mixer().IsManagedStream(handle)) {
        BOOL ok = ctl.Mixer().StreamSlideAttribute(handle, attrib, value, time);
        SetVirtualError(ok ? BASS_OK : BASS_ERROR_HANDLE);
        return ok;
    }
    ClearVirtualError();
    ScopedInternalBassCall guard;
    return ctl.RealBass().ChannelSlideAttribute(handle, attrib, value, time);
}

static BOOL WINAPI Hook_BASS_ChannelIsSliding(DWORD handle, DWORD attrib) {
    auto& ctl = HookController::Instance();
    if (tls_internalBassDepth > 0) return ctl.RealBass().ChannelIsSliding(handle, attrib);

    if (MixerEngine::IsVirtualSampleChannel(handle)) {
        return ctl.Mixer().SampleChannelIsSliding(handle, attrib);
    }
    if (ctl.Mixer().IsManagedStream(handle)) {
        return ctl.Mixer().StreamIsSliding(handle, attrib);
    }
    ClearVirtualError();
    ScopedInternalBassCall guard;
    return ctl.RealBass().ChannelIsSliding(handle, attrib);
}

static DWORD WINAPI Hook_BASS_ChannelGetData(DWORD handle, void* buffer, DWORD length) {
    auto& ctl = HookController::Instance();
    if (tls_internalBassDepth > 0) return ctl.RealBass().ChannelGetData(handle, buffer, length);

    const bool sample = MixerEngine::IsVirtualSampleChannel(handle);
    if (sample || ctl.Mixer().IsManagedStream(handle)) {
        const bool fft = (length & BASS_DATA_FFT256) != 0;
        const DWORD fftCode = length & 0x0Fu;
        if ((fft && fftCode > 7) || (!buffer && length != BASS_DATA_AVAILABLE)) {
            SetVirtualError(BASS_ERROR_ILLPARAM);
            return static_cast<DWORD>(-1);
        }
        if (sample) {
            if (!ctl.Mixer().HasSampleChannel(handle)) {
                SetVirtualError(BASS_ERROR_HANDLE);
                return static_cast<DWORD>(-1);
            }
            SetVirtualError(BASS_OK);
            if (!fft) return 0;
            const size_t bytes = ((256u << fftCode) / 2) * sizeof(float);
            memset(buffer, 0, bytes);
            return static_cast<DWORD>(bytes);
        }
        DWORD result = ctl.Mixer().StreamGetData(handle, buffer, length);
        SetVirtualError(result == static_cast<DWORD>(-1) ? BASS_ERROR_NOTAVAIL : BASS_OK);
        return result;
    }
    ClearVirtualError();
    ScopedInternalBassCall guard;
    return ctl.RealBass().ChannelGetData(handle, buffer, length);
}

static DWORD WINAPI Hook_BASS_ChannelGetLevel(DWORD handle) {
    auto& ctl = HookController::Instance();
    if (tls_internalBassDepth > 0) return ctl.RealBass().ChannelGetLevel(handle);

    if (ctl.Mixer().IsManagedStream(handle)) {
        return ctl.Mixer().StreamGetLevel(handle);
    }
    if (MixerEngine::IsVirtualSampleChannel(handle)) {
        return 0;
    }
    ClearVirtualError();
    ScopedInternalBassCall guard;
    return ctl.RealBass().ChannelGetLevel(handle);
}

static BOOL WINAPI Hook_BASS_ChannelGetLevelEx(DWORD handle, float* levels, float length, DWORD flags) {
    auto& ctl = HookController::Instance();
    if (tls_internalBassDepth > 0) return ctl.RealBass().ChannelGetLevelEx(handle, levels, length, flags);

    if (ctl.Mixer().IsManagedStream(handle)) {
        return ctl.Mixer().StreamGetLevelEx(handle, levels, length, flags);
    }
    ClearVirtualError();
    ScopedInternalBassCall guard;
    return ctl.RealBass().ChannelGetLevelEx(handle, levels, length, flags);
}

static BOOL WINAPI Hook_BASS_ChannelGetInfo(DWORD handle, BASS_CHANNELINFO* info) {
    auto& ctl = HookController::Instance();
    if (tls_internalBassDepth > 0) return ctl.RealBass().ChannelGetInfo(handle, info);

    if (MixerEngine::IsVirtualSampleChannel(handle)) {
        BOOL ok = ctl.Mixer().SampleChannelGetInfo(handle, info);
        SetVirtualError(ok ? BASS_OK : BASS_ERROR_HANDLE);
        return ok;
    }
    if (ctl.Mixer().IsManagedStream(handle)) {
        BOOL ok = ctl.Mixer().StreamGetInfo(handle, info);
        SetVirtualError(ok ? BASS_OK : BASS_ERROR_HANDLE);
        return ok;
    }
    ClearVirtualError();
    ScopedInternalBassCall guard;
    return ctl.RealBass().ChannelGetInfo(handle, info);
}

static DWORD WINAPI Hook_BASS_ChannelFlags(DWORD handle, DWORD flags, DWORD mask) {
    auto& ctl = HookController::Instance();
    if (tls_internalBassDepth > 0) return ctl.RealBass().ChannelFlags(handle, flags, mask);

    if (MixerEngine::IsVirtualSampleChannel(handle)) {
        return ctl.Mixer().SampleChannelFlags(handle, flags, mask);
    }
    if (ctl.Mixer().IsManagedStream(handle)) {
        ClearVirtualError();
        return ctl.Mixer().StreamFlags(handle, flags, mask);
    }
    ClearVirtualError();
    ScopedInternalBassCall guard;
    return ctl.RealBass().ChannelFlags(handle, flags, mask);
}

static BOOL WINAPI Hook_BASS_ChannelSetDevice(DWORD handle, DWORD device) {
    auto& ctl = HookController::Instance();
    if (tls_internalBassDepth > 0) return ctl.RealBass().ChannelSetDevice(handle, device);

    if (MixerEngine::IsVirtualSampleChannel(handle) || ctl.Mixer().IsManagedStream(handle)) {
        SetVirtualError(BASS_OK);
        return TRUE;
    }
    ClearVirtualError();
    ScopedInternalBassCall guard;
    return ctl.RealBass().ChannelSetDevice(handle, ctl.NativeMusic() ? device : 0);
}

static DWORD WINAPI Hook_BASS_ChannelGetDevice(DWORD handle) {
    auto& ctl = HookController::Instance();
    if (tls_internalBassDepth > 0) return ctl.RealBass().ChannelGetDevice(handle);

    ClearVirtualError();
    ScopedInternalBassCall guard;
    if (MixerEngine::IsVirtualSampleChannel(handle) || ctl.Mixer().IsManagedStream(handle)) {
        return ctl.NativeMusic() ? ctl.RealBass().GetDevice() : ctl.VirtualGetDevice();
    }
    return ctl.RealBass().ChannelGetDevice(handle);
}

} // namespace

// ============================================================================
// HookController Implementation
// ============================================================================

HookController& HookController::Instance() {
    static HookController inst;
    return inst;
}

HookController::HookController() {
    InitializeCriticalSection(&hookCs_);
    InitializeCriticalSection(&devCs_);
    mixer_.SetBassApi(&realBass_);
}

HookController::~HookController() {
    DeleteCriticalSection(&devCs_);
    DeleteCriticalSection(&hookCs_);
}

void HookController::RenderBridge(float* outL, float* outR, long frames, double sampleRate, int64_t qpcTimestamp, void* user) {
    HookController* self = static_cast<HookController*>(user);
    long outLat = self->asio_.GetOutputLatencySamples();
    self->mixer_.Render(outL, outR, frames, sampleRate, qpcTimestamp, outLat);
}

static bool IsControlUiProcess() {
    wchar_t exePath[MAX_PATH]{};
    GetModuleFileNameW(nullptr, exePath, MAX_PATH);
    return EndsWithIgnoreCaseW(exePath, L"OsuAsioControl.exe") ||
           EndsWithIgnoreCaseW(exePath, L"powershell.exe");
}

void HookController::OnProcessAttach(HMODULE selfModule) {
    selfModule_ = selfModule;
    shuttingDown_.store(false, std::memory_order_release);

    // When loaded by our own UI control panel (for driver probe/test chime), do NOT install hooks or claim osu! IPC slot.
    if (IsControlUiProcess()) {
        return;
    }

    // The route determines which exports we intercept. Never change it under live handles.
    InitSharedMemory();
    if (shared_) {
        nativeMusic_ = shared_->nativeMusic != 0;
        shared_->activeNativeMusic = nativeMusic_;
    }

    // Install lightweight LoadLibrary hooks immediately (safe in DllMain: pure VirtualProtect + memcpy)
    InstallLoaderHooks();

    // If bass.dll / bass_fx.dll are already loaded (hot-attach), hook them immediately!
    if (HMODULE hb = GetModuleHandleW(L"bass.dll")) {
        TryHookBassModule(hb);
    }
    if (!nativeMusic_) TryHookBassFxModule(GetModuleHandleW(L"bass_fx.dll"));

    // Handle pending sample output startup, UI commands and telemetry outside DllMain.
    ipcThread_ = CreateThread(nullptr, 0, IpcThreadProc, this, 0, nullptr);
}

void HookController::OnProcessDetach(bool processTerminating) {
    shuttingDown_.store(true, std::memory_order_release);
    if (shared_) {
        shared_->hookAttached = 0;
        shared_->asioRunning = 0;
    }
    if (processTerminating) {
        // Under Windows process exit, OS already terminated worker threads; never wait under loader lock.
        asio_.FastShutdownOnProcessExit();
        mixer_.FastShutdownOnProcessExit();
        return;
    }
    if (cmdEvent_) SetEvent(cmdEvent_);
    if (ipcThread_) {
        WaitForSingleObject(ipcThread_, 1500);
        CloseHandle(ipcThread_);
        ipcThread_ = nullptr;
    }

    asio_.Stop();
    mixer_.StopThreads();
    mixer_.ResetAllAudio();

    if (shared_) {
        UnmapViewOfFile(shared_);
        shared_ = nullptr;
    }
    if (shmHandle_) {
        CloseHandle(shmHandle_);
        shmHandle_ = nullptr;
    }
    if (cmdEvent_) {
        CloseHandle(cmdEvent_);
        cmdEvent_ = nullptr;
    }

    RemoveAllHooks();
}

void HookController::InstallLoaderHooks() {
    HMODULE hKb = GetModuleHandleW(L"kernelbase.dll");
    HMODULE hK32 = GetModuleHandleW(L"kernel32.dll");

    void* pExW = hKb ? reinterpret_cast<void*>(GetProcAddress(hKb, "LoadLibraryExW")) : nullptr;
    if (!pExW && hK32) {
        pExW = reinterpret_cast<void*>(GetProcAddress(hK32, "LoadLibraryExW"));
    }
    if (pExW) {
        x86hook::Install(g_detours.LoadLibraryExW, pExW, reinterpret_cast<void*>(Hook_LoadLibraryExW),
                         reinterpret_cast<void**>(&g_origLoadLibraryExW));
    }

    void* pW = hK32 ? reinterpret_cast<void*>(GetProcAddress(hK32, "LoadLibraryW")) : nullptr;
    if (pW && pW != pExW) {
        x86hook::Install(g_detours.LoadLibraryW, pW, reinterpret_cast<void*>(Hook_LoadLibraryW),
                         reinterpret_cast<void**>(&g_origLoadLibraryW));
    }
}

void HookController::RemoveAllHooks() {
    x86hook::Remove(g_detours.LoadLibraryW);
    x86hook::Remove(g_detours.LoadLibraryExW);

    x86hook::Remove(g_detours.FX_TempoCreate);
    x86hook::Remove(g_detours.FX_ReverseCreate);

    x86hook::Remove(g_detours.ChannelGetDevice);
    x86hook::Remove(g_detours.ChannelSetDevice);
    x86hook::Remove(g_detours.ChannelFlags);
    x86hook::Remove(g_detours.ChannelGetInfo);
    x86hook::Remove(g_detours.ChannelGetLevelEx);
    x86hook::Remove(g_detours.ChannelGetLevel);
    x86hook::Remove(g_detours.ChannelGetData);
    x86hook::Remove(g_detours.ChannelIsSliding);
    x86hook::Remove(g_detours.ChannelSlideAttribute);
    x86hook::Remove(g_detours.ChannelGetAttribute);
    x86hook::Remove(g_detours.ChannelSetAttribute);
    x86hook::Remove(g_detours.ChannelSeconds2Bytes);
    x86hook::Remove(g_detours.ChannelBytes2Seconds);
    x86hook::Remove(g_detours.ChannelGetLength);
    x86hook::Remove(g_detours.ChannelSetPosition);
    x86hook::Remove(g_detours.ChannelGetPosition);
    x86hook::Remove(g_detours.ChannelIsActive);
    x86hook::Remove(g_detours.ChannelStop);
    x86hook::Remove(g_detours.ChannelPause);
    x86hook::Remove(g_detours.ChannelPlay);

    x86hook::Remove(g_detours.SampleStop);
    x86hook::Remove(g_detours.SampleGetChannel);
    x86hook::Remove(g_detours.SampleFree);
    x86hook::Remove(g_detours.SampleSetData);
    x86hook::Remove(g_detours.SampleCreate);
    x86hook::Remove(g_detours.SampleLoad);

    x86hook::Remove(g_detours.StreamFree);
    x86hook::Remove(g_detours.StreamCreateFileUser);
    x86hook::Remove(g_detours.StreamCreateFile);
    x86hook::Remove(g_detours.StreamCreate);

    x86hook::Remove(g_detours.SetVolume);
    x86hook::Remove(g_detours.GetVolume);
    x86hook::Remove(g_detours.IsStarted);
    x86hook::Remove(g_detours.Pause);
    x86hook::Remove(g_detours.Stop);
    x86hook::Remove(g_detours.Start);
    x86hook::Remove(g_detours.ErrorGetCode);
    x86hook::Remove(g_detours.GetConfig);
    x86hook::Remove(g_detours.SetConfig);
    x86hook::Remove(g_detours.GetInfo);
    x86hook::Remove(g_detours.GetDeviceInfo);
    x86hook::Remove(g_detours.SetDevice);
    x86hook::Remove(g_detours.GetDevice);
    x86hook::Remove(g_detours.Free);
    x86hook::Remove(g_detours.Init);
}

bool HookController::TryHookBassModule(HMODULE hBass) {
    if (!hBass) return false;
    EnterCriticalSection(&hookCs_);
    if (hBass_ == hBass && hookedBassCount_.load(std::memory_order_relaxed) > 0) {
        LeaveCriticalSection(&hookCs_);
        return true;
    }
    hBass_ = hBass;

    uint32_t count = 0;
    auto hookFn = [&](x86hook::Detour& d, const char* name, void* repl, auto& origOut, bool intercept = true) {
        void* p = reinterpret_cast<void*>(GetProcAddress(hBass, name));
        if (!intercept) {
            origOut = reinterpret_cast<std::remove_reference_t<decltype(origOut)>>(p);
            return;
        }
        if (p && x86hook::Install(d, p, repl, reinterpret_cast<void**>(&origOut))) {
            ++count;
        }
    };

    // Unhooked direct pointers used internally by mixer
    realBass_.SampleGetData = reinterpret_cast<PFN_BASS_SampleGetData>(reinterpret_cast<void*>(GetProcAddress(hBass, "BASS_SampleGetData")));
    realBass_.SampleGetInfo = reinterpret_cast<PFN_BASS_SampleGetInfo>(reinterpret_cast<void*>(GetProcAddress(hBass, "BASS_SampleGetInfo")));
    realBass_.SampleSetInfo = reinterpret_cast<PFN_BASS_SampleSetInfo>(reinterpret_cast<void*>(GetProcAddress(hBass, "BASS_SampleSetInfo")));

    hookFn(g_detours.Init, "BASS_Init", reinterpret_cast<void*>(Hook_BASS_Init), realBass_.Init);
    hookFn(g_detours.Free, "BASS_Free", reinterpret_cast<void*>(Hook_BASS_Free), realBass_.Free);
    hookFn(g_detours.GetDevice, "BASS_GetDevice", reinterpret_cast<void*>(Hook_BASS_GetDevice), realBass_.GetDevice, !nativeMusic_);
    hookFn(g_detours.SetDevice, "BASS_SetDevice", reinterpret_cast<void*>(Hook_BASS_SetDevice), realBass_.SetDevice, !nativeMusic_);
    hookFn(g_detours.GetDeviceInfo, "BASS_GetDeviceInfo", reinterpret_cast<void*>(Hook_BASS_GetDeviceInfo), realBass_.GetDeviceInfo, !nativeMusic_);
    hookFn(g_detours.GetInfo, "BASS_GetInfo", reinterpret_cast<void*>(Hook_BASS_GetInfo), realBass_.GetInfo, !nativeMusic_);
    hookFn(g_detours.SetConfig, "BASS_SetConfig", reinterpret_cast<void*>(Hook_BASS_SetConfig), realBass_.SetConfig);
    hookFn(g_detours.GetConfig, "BASS_GetConfig", reinterpret_cast<void*>(Hook_BASS_GetConfig), realBass_.GetConfig);
    hookFn(g_detours.ErrorGetCode, "BASS_ErrorGetCode", reinterpret_cast<void*>(Hook_BASS_ErrorGetCode), realBass_.ErrorGetCode);
    hookFn(g_detours.Start, "BASS_Start", reinterpret_cast<void*>(Hook_BASS_Start), realBass_.Start);
    hookFn(g_detours.Stop, "BASS_Stop", reinterpret_cast<void*>(Hook_BASS_Stop), realBass_.Stop);
    hookFn(g_detours.Pause, "BASS_Pause", reinterpret_cast<void*>(Hook_BASS_Pause), realBass_.Pause);
    hookFn(g_detours.IsStarted, "BASS_IsStarted", reinterpret_cast<void*>(Hook_BASS_IsStarted), realBass_.IsStarted, !nativeMusic_);
    hookFn(g_detours.GetVolume, "BASS_GetVolume", reinterpret_cast<void*>(Hook_BASS_GetVolume), realBass_.GetVolume, !nativeMusic_);
    hookFn(g_detours.SetVolume, "BASS_SetVolume", reinterpret_cast<void*>(Hook_BASS_SetVolume), realBass_.SetVolume);

    if (!nativeMusic_) {
        hookFn(g_detours.StreamCreate, "BASS_StreamCreate", reinterpret_cast<void*>(Hook_BASS_StreamCreate), realBass_.StreamCreate);
        hookFn(g_detours.StreamCreateFile, "BASS_StreamCreateFile", reinterpret_cast<void*>(Hook_BASS_StreamCreateFile), realBass_.StreamCreateFile);
        hookFn(g_detours.StreamCreateFileUser, "BASS_StreamCreateFileUser", reinterpret_cast<void*>(Hook_BASS_StreamCreateFileUser), realBass_.StreamCreateFileUser);
        hookFn(g_detours.StreamFree, "BASS_StreamFree", reinterpret_cast<void*>(Hook_BASS_StreamFree), realBass_.StreamFree);
    }

    hookFn(g_detours.SampleLoad, "BASS_SampleLoad", reinterpret_cast<void*>(Hook_BASS_SampleLoad), realBass_.SampleLoad);
    hookFn(g_detours.SampleCreate, "BASS_SampleCreate", reinterpret_cast<void*>(Hook_BASS_SampleCreate), realBass_.SampleCreate);
    hookFn(g_detours.SampleSetData, "BASS_SampleSetData", reinterpret_cast<void*>(Hook_BASS_SampleSetData), realBass_.SampleSetData);
    hookFn(g_detours.SampleFree, "BASS_SampleFree", reinterpret_cast<void*>(Hook_BASS_SampleFree), realBass_.SampleFree);
    hookFn(g_detours.SampleGetChannel, "BASS_SampleGetChannel", reinterpret_cast<void*>(Hook_BASS_SampleGetChannel), realBass_.SampleGetChannel);
    hookFn(g_detours.SampleStop, "BASS_SampleStop", reinterpret_cast<void*>(Hook_BASS_SampleStop), realBass_.SampleStop);

    hookFn(g_detours.ChannelPlay, "BASS_ChannelPlay", reinterpret_cast<void*>(Hook_BASS_ChannelPlay), realBass_.ChannelPlay);
    hookFn(g_detours.ChannelPause, "BASS_ChannelPause", reinterpret_cast<void*>(Hook_BASS_ChannelPause), realBass_.ChannelPause);
    hookFn(g_detours.ChannelStop, "BASS_ChannelStop", reinterpret_cast<void*>(Hook_BASS_ChannelStop), realBass_.ChannelStop);
    hookFn(g_detours.ChannelIsActive, "BASS_ChannelIsActive", reinterpret_cast<void*>(Hook_BASS_ChannelIsActive), realBass_.ChannelIsActive);
    hookFn(g_detours.ChannelGetPosition, "BASS_ChannelGetPosition", reinterpret_cast<void*>(Hook_BASS_ChannelGetPosition), realBass_.ChannelGetPosition);
    hookFn(g_detours.ChannelSetPosition, "BASS_ChannelSetPosition", reinterpret_cast<void*>(Hook_BASS_ChannelSetPosition), realBass_.ChannelSetPosition);
    hookFn(g_detours.ChannelGetLength, "BASS_ChannelGetLength", reinterpret_cast<void*>(Hook_BASS_ChannelGetLength), realBass_.ChannelGetLength);
    hookFn(g_detours.ChannelBytes2Seconds, "BASS_ChannelBytes2Seconds", reinterpret_cast<void*>(Hook_BASS_ChannelBytes2Seconds), realBass_.ChannelBytes2Seconds);
    hookFn(g_detours.ChannelSeconds2Bytes, "BASS_ChannelSeconds2Bytes", reinterpret_cast<void*>(Hook_BASS_ChannelSeconds2Bytes), realBass_.ChannelSeconds2Bytes);
    hookFn(g_detours.ChannelSetAttribute, "BASS_ChannelSetAttribute", reinterpret_cast<void*>(Hook_BASS_ChannelSetAttribute), realBass_.ChannelSetAttribute);
    hookFn(g_detours.ChannelGetAttribute, "BASS_ChannelGetAttribute", reinterpret_cast<void*>(Hook_BASS_ChannelGetAttribute), realBass_.ChannelGetAttribute);
    hookFn(g_detours.ChannelSlideAttribute, "BASS_ChannelSlideAttribute", reinterpret_cast<void*>(Hook_BASS_ChannelSlideAttribute), realBass_.ChannelSlideAttribute);
    hookFn(g_detours.ChannelIsSliding, "BASS_ChannelIsSliding", reinterpret_cast<void*>(Hook_BASS_ChannelIsSliding), realBass_.ChannelIsSliding);
    hookFn(g_detours.ChannelGetData, "BASS_ChannelGetData", reinterpret_cast<void*>(Hook_BASS_ChannelGetData), realBass_.ChannelGetData);
    hookFn(g_detours.ChannelGetLevel, "BASS_ChannelGetLevel", reinterpret_cast<void*>(Hook_BASS_ChannelGetLevel), realBass_.ChannelGetLevel);
    hookFn(g_detours.ChannelGetLevelEx, "BASS_ChannelGetLevelEx", reinterpret_cast<void*>(Hook_BASS_ChannelGetLevelEx), realBass_.ChannelGetLevelEx);
    hookFn(g_detours.ChannelGetInfo, "BASS_ChannelGetInfo", reinterpret_cast<void*>(Hook_BASS_ChannelGetInfo), realBass_.ChannelGetInfo);
    hookFn(g_detours.ChannelFlags, "BASS_ChannelFlags", reinterpret_cast<void*>(Hook_BASS_ChannelFlags), realBass_.ChannelFlags);
    hookFn(g_detours.ChannelSetDevice, "BASS_ChannelSetDevice", reinterpret_cast<void*>(Hook_BASS_ChannelSetDevice), realBass_.ChannelSetDevice);
    hookFn(g_detours.ChannelGetDevice, "BASS_ChannelGetDevice", reinterpret_cast<void*>(Hook_BASS_ChannelGetDevice), realBass_.ChannelGetDevice);

    hookedBassCount_.store(count, std::memory_order_release);

    // Detect hot-attach into an already-running osu!.exe where BASS was already initialized on WASAPI/DSound.
    // Only the full-ASIO route needs osu!'s device poller to migrate the music.
    if (!bassInitialized_.load(std::memory_order_acquire) && realBass_.GetDevice) {
        ScopedInternalBassCall guard;
        DWORD existingDev = realBass_.GetDevice();
        if (existingDev != static_cast<DWORD>(-1) && existingDev != 0) {
            BASS_DEVICEINFO oldInfo{};
            if (nativeMusic_) {
                // Start only the sample output on the IPC thread, outside the loader lock.
                sampleStartPending_.store(true, std::memory_order_release);
            } else if (realBass_.GetDeviceInfo && realBass_.GetDeviceInfo(existingDev, &oldInfo)) {
                EnterCriticalSection(&devCs_);
                hotAttachOldDevIndex_ = existingDev;
                hotAttachOldDevName_ = oldInfo.name ? oldInfo.name : "";
                hotAttachOldDevDriver_ = oldInfo.driver ? oldInfo.driver : "wasapi";
                LeaveCriticalSection(&devCs_);
                hotAttachPendingReinit_.store(true, std::memory_order_release);
            }
        }
    }

    LeaveCriticalSection(&hookCs_);
    return count > 0;
}

bool HookController::TryHookBassFxModule(HMODULE hBassFx) {
    if (!hBassFx || nativeMusic_) return false;
    EnterCriticalSection(&hookCs_);
    if (hBassFx_ == hBassFx && hookedBassFxCount_.load(std::memory_order_relaxed) > 0) {
        LeaveCriticalSection(&hookCs_);
        return true;
    }
    hBassFx_ = hBassFx;

    uint32_t count = 0;
    realBass_.FX_TempoGetRateRatio = reinterpret_cast<PFN_BASS_FX_TempoGetRateRatio>(reinterpret_cast<void*>(GetProcAddress(hBassFx, "BASS_FX_TempoGetRateRatio")));
    realBass_.FX_TempoGetSource = reinterpret_cast<PFN_BASS_FX_TempoGetSource>(reinterpret_cast<void*>(GetProcAddress(hBassFx, "BASS_FX_TempoGetSource")));

    if (void* p = reinterpret_cast<void*>(GetProcAddress(hBassFx, "BASS_FX_TempoCreate"))) {
        if (x86hook::Install(g_detours.FX_TempoCreate, p, reinterpret_cast<void*>(Hook_BASS_FX_TempoCreate),
                             reinterpret_cast<void**>(&realBass_.FX_TempoCreate))) {
            ++count;
        }
    }
    if (void* p = reinterpret_cast<void*>(GetProcAddress(hBassFx, "BASS_FX_ReverseCreate"))) {
        if (x86hook::Install(g_detours.FX_ReverseCreate, p, reinterpret_cast<void*>(Hook_BASS_FX_ReverseCreate),
                             reinterpret_cast<void**>(&realBass_.FX_ReverseCreate))) {
            ++count;
        }
    }

    hookedBassFxCount_.store(count, std::memory_order_release);
    LeaveCriticalSection(&hookCs_);
    return count > 0;
}

// ============================================================================
// Native BASS playback, with ASIO serving only sample channels
// ============================================================================

// Called with nativeDeviceMutex_ held. On hot-attach BASS is already playing, so
// take its current settings without changing the device or restarting the song.
void HookController::StartSampleOutput() {
    ScopedInternalBassCall guard;
    float volume = realBass_.GetVolume ? realBass_.GetVolume() : 1.0f;
    DWORD sampleVolume = realBass_.GetConfig ? realBass_.GetConfig(BASS_CONFIG_GVOL_SAMPLE) : 10000;
    if (volume >= 0 && volume <= 1) mixer_.Settings().bassGlobalVolume.store(volume);
    if (sampleVolume <= 10000) mixer_.Settings().bassGVolSample.store(sampleVolume / 10000.0f);
    mixer_.SetGlobalPaused(realBass_.IsStarted && !realBass_.IsStarted());
    mixer_.StartThreads();
    bassInitialized_.store(true, std::memory_order_release);
    ApplyConfigFromShared(false);
    // A busy or exclusive ASIO driver must not turn a successful BASS_Init into a failure.
    if (!asio_.IsRunning()) asio_.Start(CurrentConfig(), RenderBridge, this);
    PublishTelemetry();
}

BOOL HookController::NativeInit(int device, DWORD freq, DWORD flags, HWND win, const void* dsguid) {
    std::lock_guard<std::mutex> lock(nativeDeviceMutex_);
    ClearVirtualError();
    ScopedInternalBassCall guard;
    if (!realBass_.Init(device, freq, flags, win, dsguid)) return FALSE;
    if (device != 0) {
        sampleStartPending_.store(false, std::memory_order_release);
        StartSampleOutput();
    }
    return TRUE;
}

BOOL HookController::NativeFree() {
    std::lock_guard<std::mutex> lock(nativeDeviceMutex_);
    ClearVirtualError();
    ScopedInternalBassCall guard;
    DWORD device = realBass_.GetDevice();
    if (!realBass_.Free()) return FALSE;
    if (device != 0) {
        sampleStartPending_.store(false, std::memory_order_release);
        bassInitialized_.store(false, std::memory_order_release);
        asio_.Stop();
        mixer_.ResetAllAudio();
        PublishTelemetry();
    }
    return TRUE;
}

// ============================================================================
// Virtual ASIO Device Presentation for osu!.exe
// ============================================================================

void HookController::RefreshVirtualDevices() {
    EnterCriticalSection(&devCs_);
    if (!virtualDevices_.empty()) {
        LeaveCriticalSection(&devCs_);
        return;
    }

    // Index 0: Standard BASS "No sound"
    VirtualDeviceEntry noSnd;
    noSnd.name = "No sound";
    noSnd.driver = "";
    noSnd.isNoSound = true;
    virtualDevices_.push_back(noSnd);

    auto drivers = AsioEngine::EnumerateDrivers();
    // Sort drivers cleanly: configured driver first, then dedicated external USB DACs, then Realtek, then generic wrappers
    std::string pref = CurrentConfig().preferredDriverName;
    auto drvScore = [&](const AsioDriverDesc& d) -> int {
        if (!pref.empty() && _stricmp(d.name.c_str(), pref.c_str()) == 0) return 0;
        std::string low = d.name;
        for (char& c : low) if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
        if (low.find("asio4all") != std::string::npos || low.find("fl studio") != std::string::npos || low.find("flexasio") != std::string::npos) return 3;
        if (low.find("realtek") != std::string::npos) return 2;
        return 1;
    };
    std::stable_sort(drivers.begin(), drivers.end(), [&](const AsioDriverDesc& a, const AsioDriverDesc& b) {
        return drvScore(a) < drvScore(b);
    });

    for (const auto& d : drivers) {
        VirtualDeviceEntry e;
        e.name = "ASIO: " + d.name;
        e.driver = d.clsidStr;
        e.asioDriverName = d.name;
        e.isNoSound = false;
        virtualDevices_.push_back(e);
    }

    if (virtualDevices_.size() == 1) {
        VirtualDeviceEntry fallback;
        fallback.name = "ASIO: Default";
        fallback.driver = "ASIO";
        fallback.asioDriverName = "";
        virtualDevices_.push_back(fallback);
    }

    LeaveCriticalSection(&devCs_);
}

BOOL HookController::VirtualGetDeviceInfo(DWORD device, BASS_DEVICEINFO* info) {
    if (!info) {
        SetVirtualError(BASS_ERROR_ILLPARAM);
        return FALSE;
    }
    RefreshVirtualDevices();

    // During hot-attach auto-migration (osu! was already initialized on WASAPI before our DLL injected):
    // Report the old WASAPI device as disabled (flags=0) and our ASIO device as the new Default+Enabled,
    // prompting osu!'s own AudioEngine poller to cleanly Free WASAPI and Init ASIO on its main thread!
    if (hotAttachPendingReinit_.load(std::memory_order_acquire)) {
        EnterCriticalSection(&devCs_);
        DWORD oldDev = hotAttachOldDevIndex_;
        if (device == oldDev) {
            info->name = hotAttachOldDevName_.c_str();
            info->driver = hotAttachOldDevDriver_.empty() ? "wasapi" : hotAttachOldDevDriver_.c_str();
            info->flags = 0; // Not enabled, not default -> triggers clean re-init!
            LeaveCriticalSection(&devCs_);
            SetVirtualError(BASS_OK);
            return TRUE;
        }
        // Shift ASIO virtual device(s) around oldDev so Device count & default clearly advertise ASIO
        DWORD mapped = (device > oldDev) ? (device - 1) : device;
        if (mapped < virtualDevices_.size()) {
            const auto& entry = virtualDevices_[mapped];
            info->name = entry.name.c_str();
            info->driver = entry.driver.empty() ? nullptr : entry.driver.c_str();
            DWORD flags = BASS_DEVICE_ENABLED;
            if (mapped == 1) flags |= BASS_DEVICE_DEFAULT;
            info->flags = flags;
            LeaveCriticalSection(&devCs_);
            SetVirtualError(BASS_OK);
            return TRUE;
        }
        LeaveCriticalSection(&devCs_);
        SetVirtualError(BASS_ERROR_DEVICE);
        return FALSE;
    }

    EnterCriticalSection(&devCs_);
    if (device >= virtualDevices_.size()) {
        LeaveCriticalSection(&devCs_);
        SetVirtualError(BASS_ERROR_DEVICE);
        return FALSE;
    }

    const auto& entry = virtualDevices_[device];
    info->name = entry.name.c_str();
    info->driver = entry.driver.empty() ? nullptr : entry.driver.c_str();
    DWORD flags = BASS_DEVICE_ENABLED;
    if (device == 1) flags |= BASS_DEVICE_DEFAULT;
    if (bassInitialized_.load(std::memory_order_acquire) && device == activeVirtualDevice_) {
        flags |= BASS_DEVICE_INIT;
    }
    info->flags = flags;
    LeaveCriticalSection(&devCs_);

    SetVirtualError(BASS_OK);
    return TRUE;
}

DWORD HookController::VirtualGetDevice() const {
    if (hotAttachPendingReinit_.load(std::memory_order_acquire)) {
        return hotAttachOldDevIndex_;
    }
    if (!bassInitialized_.load(std::memory_order_acquire)) {
        return static_cast<DWORD>(-1);
    }
    return activeVirtualDevice_;
}

BOOL HookController::VirtualSetDevice(DWORD device) {
    RefreshVirtualDevices();
    if (device < virtualDevices_.size()) {
        activeVirtualDevice_ = device;
        SetVirtualError(BASS_OK);
        return TRUE;
    }
    SetVirtualError(BASS_ERROR_DEVICE);
    return FALSE;
}

BOOL HookController::VirtualGetInfo(BASS_INFO* info) {
    if (!info) {
        SetVirtualError(BASS_ERROR_ILLPARAM);
        return FALSE;
    }
    memset(info, 0, sizeof(BASS_INFO));
    AsioStatus st = asio_.GetStatus();
    double sr = (st.sampleRate > 0.0) ? st.sampleRate : 44100.0;
    DWORD latMs = static_cast<DWORD>(std::lround(static_cast<double>(st.outputLatency) / sr * 1000.0));
    DWORD bufMs = static_cast<DWORD>(std::lround(static_cast<double>(st.bufferSize) / sr * 1000.0));

    info->flags = 0; // Explicitly NOT BASS_DEVICE_DSOUND (0x40000) => osu! treats as low-latency mode
    info->minrate = 8000;
    info->maxrate = 384000;
    info->minbuf = (bufMs > 0) ? bufMs : 1;
    info->latency = (latMs > 0) ? latMs : 1;
    info->dsver = 9;
    info->speakers = 2;
    info->freq = static_cast<DWORD>(std::lround(sr));
    SetVirtualError(BASS_OK);
    return TRUE;
}

BOOL HookController::VirtualInit(int device, DWORD /*freq*/, DWORD /*flags*/, HWND win, const void* /*dsguid*/) {
    // Clear hot-attach migration flag as soon as osu! calls BASS_Init
    hotAttachPendingReinit_.store(false, std::memory_order_release);

    // Load latest config before initializing ASIO
    ApplyConfigFromShared(false);
    RefreshVirtualDevices();

    // Always initialize real BASS on No-Sound device 0 so it never locks WASAPI/DirectSound!
    BOOL realOk = FALSE;
    {
        ScopedInternalBassCall guard;
        realOk = realBass_.Init(0, 44100, 0, win, nullptr);
        if (!realOk && realBass_.ErrorGetCode && realBass_.ErrorGetCode() == BASS_ERROR_ALREADY) {
            realOk = TRUE;
        }
    }
    if (!realOk) {
        return FALSE;
    }

    // Determine which ASIO driver corresponds to requested virtual device
    AsioEngineConfig cfg = CurrentConfig();
    DWORD chosenVirtual = 1;
    EnterCriticalSection(&devCs_);
    if (device >= 1 && static_cast<size_t>(device) < virtualDevices_.size()) {
        chosenVirtual = static_cast<DWORD>(device);
        if (!virtualDevices_[device].asioDriverName.empty()) {
            cfg.preferredDriverName = virtualDevices_[device].asioDriverName;
        }
    } else if (device == 0) {
        // Explicit no-sound request
        chosenVirtual = 0;
    }
    LeaveCriticalSection(&devCs_);

    activeVirtualDevice_ = chosenVirtual;
    mixer_.StartThreads();

    if (chosenVirtual > 0) {
        bool needStart = !asio_.IsRunning();
        if (!needStart) {
            AsioStatus cur = asio_.GetStatus();
            if (!cfg.preferredDriverName.empty() &&
                _stricmp(cur.activeDriverName.c_str(), cfg.preferredDriverName.c_str()) != 0) {
                needStart = true;
            }
        }
        if (needStart) {
            bool started = asio_.Start(cfg, RenderBridge, this);
            if (!started) {
                // Still keep bassInitialized true if ASIO driver failed temporarily?
                // No: report failure cleanly only if no ASIO driver could open at all, OR retry default driver once
                if (!cfg.preferredDriverName.empty()) {
                    cfg.preferredDriverName.clear();
                    started = asio_.Start(cfg, RenderBridge, this);
                }
                if (!started) {
                    PublishTelemetry();
                    SetVirtualError(BASS_ERROR_DRIVER);
                    return FALSE;
                }
            }
        }
    }

    bassInitialized_.store(true, std::memory_order_release);
    bassStarted_.store(true, std::memory_order_release);
    mixer_.SetGlobalPaused(false);
    PublishTelemetry();
    SetVirtualError(BASS_OK);
    return TRUE;
}

BOOL HookController::VirtualFree() {
    mixer_.ResetAllAudio();
    asio_.Stop();
    bassInitialized_.store(false, std::memory_order_release);
    bassStarted_.store(false, std::memory_order_release);

    BOOL ok = TRUE;
    if (realBass_.Free) {
        ScopedInternalBassCall guard;
        ok = realBass_.Free();
    }
    PublishTelemetry();
    return ok;
}

// ============================================================================
// Shared Memory IPC, INI Config, and Telemetry Thread
// ============================================================================

void HookController::LoadConfigFromIni() {
    if (!selfModule_) return;
    wchar_t modPath[MAX_PATH]{};
    if (GetModuleFileNameW(selfModule_, modPath, MAX_PATH) >= MAX_PATH) return;
    wchar_t* slash = wcsrchr(modPath, L'\\');
    if (!slash || slash + 1 - modPath + _countof(L"config.ini") > MAX_PATH) return;
    wcscpy(slash + 1, L"config.ini");

    if (GetFileAttributesW(modPath) == INVALID_FILE_ATTRIBUTES) return;

    char iniPathA[MAX_PATH]{};
    WideCharToMultiByte(CP_ACP, 0, modPath, -1, iniPathA, MAX_PATH, nullptr, nullptr);

    char drv[128]{};
    GetPrivateProfileStringA("ASIO", "DriverName", "", drv, sizeof(drv), iniPathA);
    int sr = GetPrivateProfileIntA("ASIO", "SampleRate", 0, iniPathA);
    int bs = GetPrivateProfileIntA("ASIO", "BufferSize", 0, iniPathA);
    int chOff = GetPrivateProfileIntA("ASIO", "OutputChannelOffset", 0, iniPathA);
    int autoLat = GetPrivateProfileIntA("Audio", "AutoCompensateLatency", 1, iniPathA);
    int limiter = GetPrivateProfileIntA("Audio", "EnableSoftLimiter", 1, iniPathA);
    int quality = GetPrivateProfileIntA("Audio", "ResamplerQuality", 1, iniPathA);

    auto readFloat = [&](const char* sec, const char* key, float defVal) -> float {
        char buf[64]{};
        GetPrivateProfileStringA(sec, key, "", buf, sizeof(buf), iniPathA);
        if (!buf[0]) return defVal;
        return static_cast<float>(atof(buf));
    };

    float masterVol = readFloat("Audio", "MasterVolume", 1.0f);
    float musicTrim = readFloat("Audio", "MusicVolumeTrim", 1.0f);
    float sfxTrim = readFloat("Audio", "HitsoundVolumeTrim", 1.0f);
    float latComp = readFloat("Audio", "LatencyCompensationMs", 0.0f);

    if (shared_) {
        strncpy(shared_->driverName, drv, sizeof(shared_->driverName) - 1);
        shared_->driverName[sizeof(shared_->driverName) - 1] = '\0';
        shared_->preferredSampleRate = sr;
        shared_->preferredBufferSize = bs;
        shared_->outputChannelOffset = chOff;
        shared_->nativeMusic = GetPrivateProfileIntA("Audio", "NativeMusic", 1, iniPathA);
        shared_->masterVolume = masterVol;
        shared_->musicVolumeTrim = musicTrim;
        shared_->hitsoundVolumeTrim = sfxTrim;
        shared_->latencyCompensationMs = latComp;
        shared_->autoCompensateLatency = autoLat;
        shared_->enableSoftLimiter = limiter;
        shared_->resamplerQuality = quality;
        shared_->useTimeInfoSync = 1;
        InterlockedIncrement(reinterpret_cast<volatile LONG*>(&shared_->configSeq));
    }
}

void HookController::InitSharedMemory() {
    // Each self-test owns its telemetry and command mailbox, including hardware runs.
    wchar_t exe[MAX_PATH]{};
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    std::wstring suffix;
    if (EndsWithIgnoreCaseW(exe, L"OsuAsioSelfTest.exe"))
        suffix = L"_" + std::to_wstring(GetCurrentProcessId());
    std::wstring shmName = OSU_ASIO_SHM_NAME + suffix;
    std::wstring eventName = OSU_ASIO_CMD_EVENT + suffix;

    shmHandle_ = CreateFileMappingW(
        INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE,
        0, sizeof(OsuAsioSharedState), shmName.c_str());
    if (!shmHandle_) return;

    bool alreadyExisted = (GetLastError() == ERROR_ALREADY_EXISTS);
    shared_ = static_cast<OsuAsioSharedState*>(
        MapViewOfFile(shmHandle_, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(OsuAsioSharedState)));
    if (!shared_) {
        CloseHandle(shmHandle_);
        shmHandle_ = nullptr;
        return;
    }

    if (!alreadyExisted || shared_->magic != OSU_ASIO_IPC_MAGIC || shared_->version != OSU_ASIO_IPC_VERSION) {
        memset(shared_, 0, sizeof(OsuAsioSharedState));
        shared_->magic = OSU_ASIO_IPC_MAGIC;
        shared_->version = OSU_ASIO_IPC_VERSION;
        shared_->nativeMusic = 1;
        shared_->masterVolume = 1.0f;
        shared_->musicVolumeTrim = 1.0f;
        shared_->hitsoundVolumeTrim = 1.0f;
        shared_->latencyCompensationMs = 0.0f;
        shared_->autoCompensateLatency = 1;
        shared_->enableSoftLimiter = 1;
        shared_->resamplerQuality = 1;
        shared_->useTimeInfoSync = 1;
        LoadConfigFromIni();
    }

    cmdEvent_ = CreateEventW(nullptr, FALSE, FALSE, eventName.c_str());
    shared_->hookAttached = 1;
    shared_->osuPid = GetCurrentProcessId();
}

AsioEngineConfig HookController::CurrentConfig() {
    std::lock_guard<std::mutex> guard(configMutex_);
    return currentAsioCfg_;
}

void HookController::ApplyConfigFromShared(bool allowAsioRestart) {
    std::lock_guard<std::mutex> guard(configMutex_);
    if (!shared_) return;
    uint32_t seq = shared_->configSeq;

    auto clampF = [](float v, float lo, float hi) {
        if (!(v == v)) return lo;
        if (v < lo) return lo;
        if (v > hi) return hi;
        return v;
    };

    mixer_.Settings().masterVolume.store(clampF(shared_->masterVolume, 0.0f, 2.0f), std::memory_order_relaxed);
    mixer_.Settings().musicVolumeTrim.store(clampF(shared_->musicVolumeTrim, 0.0f, 2.0f), std::memory_order_relaxed);
    mixer_.Settings().hitsoundVolumeTrim.store(clampF(shared_->hitsoundVolumeTrim, 0.0f, 2.0f), std::memory_order_relaxed);
    mixer_.Settings().latencyCompensationMs.store(clampF(shared_->latencyCompensationMs, -100.0f, 100.0f), std::memory_order_relaxed);
    mixer_.Settings().autoCompensateLatency.store(shared_->autoCompensateLatency != 0, std::memory_order_relaxed);
    mixer_.Settings().enableSoftLimiter.store(shared_->enableSoftLimiter != 0, std::memory_order_relaxed);
    mixer_.Settings().resamplerQuality.store(shared_->resamplerQuality, std::memory_order_relaxed);

    AsioEngineConfig newCfg;
    char drvCopy[128]{};
    strncpy(drvCopy, shared_->driverName, sizeof(drvCopy) - 1);
    newCfg.preferredDriverName = drvCopy;
    newCfg.preferredSampleRate = shared_->preferredSampleRate;
    newCfg.preferredBufferSize = shared_->preferredBufferSize;
    newCfg.outputChannelOffset = shared_->outputChannelOffset;
    newCfg.useTimeInfo = (shared_->useTimeInfoSync != 0);

    bool asioChanged =
        (newCfg.preferredDriverName != currentAsioCfg_.preferredDriverName) ||
        (newCfg.preferredSampleRate != currentAsioCfg_.preferredSampleRate) ||
        (newCfg.preferredBufferSize != currentAsioCfg_.preferredBufferSize) ||
        (newCfg.outputChannelOffset != currentAsioCfg_.outputChannelOffset);

    currentAsioCfg_ = newCfg;
    lastConfigSeq_ = seq;

    if (allowAsioRestart && asioChanged && asio_.IsRunning()) {
        asio_.Restart(currentAsioCfg_);
    }
}

void HookController::PublishTelemetry() {
    std::lock_guard<std::mutex> guard(telemetryMutex_);
    if (!shared_) return;

    AsioStatus as = asio_.GetStatus();
    MixerTelemetry mt = mixer_.GetTelemetry();

    shared_->hookAttached = 1;
    shared_->osuPid = GetCurrentProcessId();
    shared_->asioRunning = as.running ? 1u : 0u;
    shared_->asioErrorCode = as.lastError;

    strncpy(shared_->activeDriverName, as.activeDriverName.c_str(), sizeof(shared_->activeDriverName) - 1);
    shared_->activeDriverName[sizeof(shared_->activeDriverName) - 1] = '\0';
    strncpy(shared_->lastErrorMsg, as.lastErrorMsg.c_str(), sizeof(shared_->lastErrorMsg) - 1);
    shared_->lastErrorMsg[sizeof(shared_->lastErrorMsg) - 1] = '\0';

    shared_->sampleRate = as.sampleRate;
    shared_->bufferSize = as.bufferSize;
    shared_->minBufferSize = as.minBufferSize;
    shared_->maxBufferSize = as.maxBufferSize;
    shared_->preferredDriverBufSize = as.preferredBufferSize;
    shared_->bufferGranularity = as.granularity;
    shared_->inputLatencySamples = as.inputLatency;
    shared_->outputLatencySamples = as.outputLatency;
    shared_->sampleType = as.sampleType;
    shared_->outputChannelCount = as.outputChannelCount;

    shared_->peakL = mt.peakL;
    shared_->peakR = mt.peakR;
    shared_->musicPeakL = mt.musicPeakL;
    shared_->musicPeakR = mt.musicPeakR;
    shared_->sfxPeakL = mt.sfxPeakL;
    shared_->sfxPeakR = mt.sfxPeakR;
    shared_->cpuLoadPercent = asio_.GetCpuLoadPercent();

    shared_->activeSampleVoices = mt.activeSampleVoices;
    shared_->loadedSampleCount = mt.loadedSampleCount;
    shared_->activeMusicStreams = mt.activeMusicStreams;
    shared_->musicPlaying = mt.musicPlaying;
    shared_->musicPositionMs = mt.musicPositionMs;
    shared_->musicLengthMs = mt.musicLengthMs;
    shared_->musicRateRatio = mt.musicRateRatio;
    shared_->musicEffectiveFreq = mt.musicEffectiveFreq;

    shared_->callbackCount = asio_.GetCallbackCount();
    shared_->xrunCount = asio_.GetXrunCount();
    shared_->hookedBassCount = hookedBassCount_.load(std::memory_order_relaxed);
    shared_->hookedBassFxCount = hookedBassFxCount_.load(std::memory_order_relaxed);
    shared_->lastHeartbeatMs = GetTickCount64();

    InterlockedIncrement(reinterpret_cast<volatile LONG*>(&shared_->telemetrySeq));
}

DWORD WINAPI HookController::IpcThreadProc(LPVOID param) {
    static_cast<HookController*>(param)->RunIpcLoop();
    return 0;
}

void HookController::RunIpcLoop() {
    ApplyConfigFromShared(false);

    while (!shuttingDown_.load(std::memory_order_acquire)) {
        // Also catch late-loaded modules if somehow missed
        if (!hBass_) {
            if (HMODULE hb = GetModuleHandleW(L"bass.dll")) TryHookBassModule(hb);
        }
        if (!nativeMusic_ && !hBassFx_) {
            if (HMODULE hfx = GetModuleHandleW(L"bass_fx.dll")) TryHookBassFxModule(hfx);
        }
        if (sampleStartPending_.load(std::memory_order_acquire)) {
            std::lock_guard<std::mutex> lock(nativeDeviceMutex_);
            if (sampleStartPending_.exchange(false)) StartSampleOutput();
        }

        if (shared_) {
            if (shared_->configSeq != lastConfigSeq_) {
                ApplyConfigFromShared(false);
            }

            uint32_t cmds = static_cast<uint32_t>(
                InterlockedExchange(reinterpret_cast<volatile LONG*>(&shared_->commandFlags), 0));
            if (cmds & CMD_OPEN_CONTROL_PANEL) {
                asio_.RequestControlPanel();
            }
            if (cmds & CMD_REINIT_ASIO) {
                ApplyConfigFromShared(false);
                if (nativeMusic_) {
                    std::lock_guard<std::mutex> lock(nativeDeviceMutex_);
                    if (IsBassInitialized() && !asio_.Start(CurrentConfig(), RenderBridge, this)) {
                        // No callbacks will advance these voices. Discard them so old loops
                        // cannot resume later when new samples have already fallen back to BASS.
                        const bool paused = mixer_.IsGlobalPaused();
                        mixer_.StopAllChannels();
                        mixer_.SetGlobalPaused(paused);
                    }
                } else if (asio_.IsRunning() || bassInitialized_.load(std::memory_order_acquire)) {
                    asio_.Restart(CurrentConfig());
                }
            }
            if (cmds & CMD_RESET_XRUNS) {
                asio_.ResetXruns();
            }
            if (cmds & CMD_PLAY_TEST_TONE) {
                mixer_.TriggerTestTone();
            }
        }

        PublishTelemetry();

        if (cmdEvent_) {
            WaitForSingleObject(cmdEvent_, 16); // ~60 Hz live meter & control responsiveness
        } else {
            Sleep(16);
        }
    }
}

} // namespace osuasio
