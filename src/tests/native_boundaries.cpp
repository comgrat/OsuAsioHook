#include "../hook/asio_engine.h"
#include "../hook/mixer_engine.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>
#include <thread>

namespace {
int failures = 0;
void Check(bool ok, const char* label) {
    std::printf("[%s] %s\n", ok ? "PASS" : "FAIL", label);
    if (!ok) ++failures;
}

HANDLE panelEntered;
HANDLE closePanel;
std::atomic<bool> released{false};
ULONG WINAPI ReleaseDriver(void*) {
    released.store(true);
    return 0;
}
ASIOError ASIO_THISCALL HoldPanel(void*) {
    SetEvent(panelEntered);
    return WaitForSingleObject(closePanel, 5000) == WAIT_OBJECT_0 ? ASE_OK : ASE_HWMalfunction;
}
ASIOError ASIO_THISCALL QueryFormat(void*, ASIOChannelInfo* info) {
    if (info->channel == 0) return ASE_HWMalfunction;
    info->type = info->channel == 1 ? 32 : ASIOSTInt24LSB;
    return ASE_OK;
}
ASIOError ASIO_THISCALL QueryLatencies(void*, long* input, long* output) {
    *input = 48;
    *output = 96;
    return ASE_OK;
}

DWORD largestRead;
QWORD decodedBytes;
BOOL WINAPI StreamInfo(DWORD, BASS_CHANNELINFO* info) {
    info->chans = 12;
    info->freq = 48000;
    info->flags = BASS_SAMPLE_FLOAT;
    return TRUE;
}
QWORD WINAPI StreamLength(DWORD, DWORD) { return 48000 * 12 * sizeof(float); }
QWORD WINAPI StreamPosition(DWORD, DWORD) { return decodedBytes; }
QWORD WINAPI SecondsToBytes(DWORD, double s) { return static_cast<QWORD>(s * 48000 * 12 * sizeof(float)); }
DWORD WINAPI ReadFrames(DWORD, void* dst, DWORD request) {
    DWORD bytes = request & ~BASS_DATA_FLOAT;
    largestRead = std::max(largestRead, bytes);
    if (bytes > 4096 || bytes % (12 * sizeof(float))) return 0;
    std::fill_n(static_cast<float*>(dst), bytes / sizeof(float), 0.125f);
    decodedBytes += bytes;
    return bytes;
}

void CheckMultichannelDecode() {
    osuasio::BassApi api{};
    api.ChannelGetInfo = StreamInfo;
    api.ChannelSeconds2Bytes = SecondsToBytes;
    api.ChannelGetData = ReadFrames;
    api.ChannelGetLength = StreamLength;
    api.ChannelGetPosition = StreamPosition;
    osuasio::MixerEngine mixer;
    mixer.SetBassApi(&api);
    bool playing = mixer.RegisterMusicStream(1, 0, false, false, 0) && mixer.StreamPlay(1, FALSE);
    Check(mixer.StreamGetData(1, nullptr, BASS_DATA_AVAILABLE) == decodedBytes,
          "Buffered byte count uses the source float frame size");
    float l[128]{}, r[128]{};
    LARGE_INTEGER qpc{};
    QueryPerformanceCounter(&qpc);
    mixer.Render(l, r, 128, 48000, qpc.QuadPart, 0);
    Check(playing && largestRead > 0 && largestRead <= 4096 && decodedBytes >= 128 * 48 &&
          l[127] > 0 && r[127] > 0, "12-channel decoder uses bounded whole-frame reads and renders stereo");
    Check(mixer.StreamGetData(1, nullptr, BASS_DATA_AVAILABLE) == decodedBytes - 128 * 48,
          "Available byte count excludes the last rendered frame");
}

// A short mono decoder. Limit successful rewinds so an unbounded retry is a test failure, not a hang.
DWORD remaining, rewinds, loopFrames;
bool stalled;
BOOL WINAPI MonoInfo(DWORD, BASS_CHANNELINFO* info) {
    info->chans = 1;
    info->freq = 48000;
    info->flags = BASS_SAMPLE_FLOAT;
    return TRUE;
}
QWORD WINAPI MonoLength(DWORD, DWORD) { return 48000 * sizeof(float); }
QWORD WINAPI MonoBytes(DWORD, double s) { return static_cast<QWORD>(s * 48000) * sizeof(float); }
BOOL WINAPI SeekMono(DWORD, QWORD pos, DWORD) {
    if (!pos && ++rewinds > 8) return FALSE;
    decodedBytes = pos;
    remaining = pos ? static_cast<DWORD>((MonoLength(0, 0) - pos) / sizeof(float)) : loopFrames;
    return TRUE;
}
DWORD WINAPI ReadMono(DWORD, void* dst, DWORD request) {
    if (stalled) return 0;
    if (!remaining) return static_cast<DWORD>(-1);
    DWORD count = std::min<DWORD>(remaining, (request & ~BASS_DATA_FLOAT) / sizeof(float));
    for (DWORD i = 0; i < count; ++i) static_cast<float*>(dst)[i] = (i + 1) * 0.01f;
    remaining -= count;
    decodedBytes += count * sizeof(float);
    return count * sizeof(float);
}
DWORD WINAPI MonoState(DWORD) { return stalled || remaining ? BASS_ACTIVE_PLAYING : BASS_ACTIVE_STOPPED; }
DWORD WINAPI RejectFlags(DWORD, DWORD, DWORD) { return static_cast<DWORD>(-1); }

void CheckStreamBoundaries() {
    osuasio::BassApi api{};
    api.ChannelGetInfo = MonoInfo;
    api.ChannelSeconds2Bytes = MonoBytes;
    api.ChannelGetData = ReadMono;
    api.ChannelGetLength = MonoLength;
    api.ChannelGetPosition = StreamPosition;
    api.ChannelSetPosition = SeekMono;
    api.ChannelIsActive = MonoState;
    api.ChannelFlags = RejectFlags;
    osuasio::MixerEngine mixer;
    mixer.SetBassApi(&api);
    float l[128]{}, r[128]{};
    auto render = [&] {
        LARGE_INTEGER qpc{};
        QueryPerformanceCounter(&qpc);
        mixer.Render(l, r, 128, 48000, qpc.QuadPart, 0);
    };
    decodedBytes = remaining = rewinds = loopFrames = 0;
    mixer.RegisterMusicStream(1, BASS_SAMPLE_LOOP, false, false, 0);
    mixer.StreamPlay(1, FALSE);
    render();
    Check(rewinds == 1 && mixer.StreamIsActive(1) == BASS_ACTIVE_STOPPED,
          "Looping empty stream stops after a single unsuccessful rewind");
    loopFrames = 256;
    rewinds = 0;
    mixer.StreamPlay(1, TRUE);
    render();
    Check(rewinds == 4 && l[100] > 0, "Short loops can rewind repeatedly while making progress");
    mixer.UnregisterMusicStream(1);

    mixer.RegisterMusicStream(2, 0, false, false, 0);
    Check(mixer.StreamFlags(2, BASS_SAMPLE_LOOP, BASS_SAMPLE_LOOP) == static_cast<DWORD>(-1),
          "Failed flag update preserves the BASS error sentinel");
    BASS_CHANNELINFO info{};
    Check(mixer.StreamGetInfo(2, &info) && !(info.flags & BASS_SAMPLE_LOOP),
          "Failed flag update does not enable looping");
    rewinds = 0;
    const QWORD tail = MonoLength(0, 0) - 16 * sizeof(float);
    mixer.StreamSetPosition(2, tail, BASS_POS_BYTE);
    mixer.StreamPlay(2, FALSE);
    render();
    Check(rewinds == 0 && l[15] > 0 && l[16] == 0 && mixer.StreamIsActive(2) == BASS_ACTIVE_STOPPED,
          "A stopped seek near EOF plays the buffered tail once without rewinding");
    float pcm[18];
    std::fill_n(pcm, 18, -1.0f);
    DWORD bytes = mixer.StreamGetData(2, pcm, sizeof(pcm));
    Check(bytes == 16 * sizeof(float) && std::fabs(pcm[15] - 0.16f) < 0.0001f && pcm[16] == -1.0f,
          "Mono float PCM reads only rendered frames and preserves the next element");
    mixer.StreamSetPosition(2, tail, BASS_POS_BYTE);
    pcm[0] = -1;
    Check(mixer.StreamGetData(2, pcm, BASS_DATA_FLOAT | sizeof(pcm)) == 0 && pcm[0] == -1,
          "Seeking invalidates old PCM before the next render");
    Check(!mixer.StreamSetAttribute(2, BASS_ATTRIB_FREQ, std::numeric_limits<float>::quiet_NaN()),
          "Non-finite playback frequency is rejected");
    mixer.UnregisterMusicStream(2);

    stalled = true;
    mixer.RegisterMusicStream(3, 0, false, false, 0);
    mixer.StreamPlay(3, FALSE);
    render();
    Check(mixer.StreamIsActive(3) == BASS_ACTIVE_STALLED, "Empty live decoder is stalled instead of stopped");
    stalled = false;
    remaining = 512;
    mixer.StartThreads();
    for (int i = 0; i < 100 && !mixer.StreamGetData(3, nullptr, BASS_DATA_AVAILABLE); ++i) Sleep(5);
    render();
    mixer.StopThreads();
    Check(l[10] > 0 && mixer.StreamIsActive(3) == BASS_ACTIVE_PLAYING,
          "Stalled decoder resumes automatically when data arrives");
}
}

namespace osuasio {
struct AsioBoundaryFixture {
    static void Run() {
        IASIOVtbl table{};
        table.controlPanel = HoldPanel;
        table.Release = ReleaseDriver;
        table.getChannelInfo = QueryFormat;
        table.getLatencies = QueryLatencies;
        IASIOObj fake{&table};
        ASIOChannelInfo info{};
        Check(AsioEngine::ReadChannelFormat(&fake, info) == ASE_HWMalfunction, "Failed ASIO channel query is rejected");
        info.channel = 1;
        Check(AsioEngine::ReadChannelFormat(&fake, info) == ASE_InvalidMode, "Unknown ASIO sample format is rejected");
        info.channel = 2;
        Check(AsioEngine::ReadChannelFormat(&fake, info) == ASE_OK, "Supported ASIO channel format is accepted");

        AsioEngine engine;
        unsigned char guard[8];
        std::fill_n(guard, sizeof(guard), 0x5a);
        float sample = 0;
        engine.ConvertFloatToAsioBuffer(&sample, guard, 1, 32);
        Check(std::all_of(guard, guard + sizeof(guard), [](unsigned char b) { return b == 0x5a; }),
              "Unsupported conversion leaves destination untouched");
        AsioEngineConfig cfg;
        cfg.preferredDriverName = "__MOCK_ASIO__";
        if (!engine.Start(cfg, nullptr, nullptr)) { Check(false, "Start modal fixture"); return; }
        engine.driver_ = &fake;
        engine.OnAsioMessage(kAsioLatenciesChanged, 0, nullptr, nullptr);
        auto status = engine.GetStatus();
        Check(status.inputLatency == 48 && status.outputLatency == 96 && engine.GetOutputLatencySamples() == 96,
              "Driver latency change updates both telemetry and clock compensation");
        engine.OnSampleRateDidChange(96000);
        Check(engine.GetStatus().sampleRate == 96000, "Driver sample rate change is visible to telemetry");
        Check(engine.OnAsioMessage(kAsioSupportsTimeInfo, 0, nullptr, nullptr) == 0,
              "Time info is not advertised without a callback");
        panelEntered = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        closePanel = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        std::atomic<bool> panelDone{false}, stopDone{false};
        std::thread panel([&] { panelDone.store(engine.OpenControlPanel()); });
        bool entered = WaitForSingleObject(panelEntered, 3000) == WAIT_OBJECT_0;
        std::thread stop([&] { engine.Stop(); stopDone.store(true); });
        Sleep(450);
        Check(entered && !panelDone.load() && !stopDone.load() && !released.load(),
              "Open modal panel keeps its driver alive while stop is pending");
        // Simulate a pending notification from the outgoing driver.
        engine.resetRequested_.store(true);
        SetEvent(closePanel);
        panel.join();
        stop.join();
        Check(panelDone.load() && stopDone.load() && released.load(), "Panel closure completes stop and releases driver");
        Check(!engine.resetRequested_.load() && !engine.GetStatus().initialized,
              "Stop clears pending resets and initialized status for the released driver");
        CloseHandle(closePanel);
        CloseHandle(panelEntered);
    }
};
}

int main() {
    CheckMultichannelDecode();
    CheckStreamBoundaries();
    osuasio::AsioBoundaryFixture::Run();
    return failures ? 1 : 0;
}
