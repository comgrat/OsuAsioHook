#include "../hook/asio_engine.h"
#include "../hook/mixer_engine.h"
#include <algorithm>
#include <cstdio>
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
    float l[128]{}, r[128]{};
    LARGE_INTEGER qpc{};
    QueryPerformanceCounter(&qpc);
    mixer.Render(l, r, 128, 48000, qpc.QuadPart, 0);
    Check(playing && largestRead > 0 && largestRead <= 4096 && decodedBytes >= 128 * 48 &&
          l[127] > 0 && r[127] > 0, "12-channel decoder uses bounded whole-frame reads and renders stereo");
}
}

namespace osuasio {
struct AsioBoundaryFixture {
    static void Run() {
        IASIOVtbl table{};
        table.controlPanel = HoldPanel;
        table.Release = ReleaseDriver;
        table.getChannelInfo = QueryFormat;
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
        panelEntered = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        closePanel = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        std::atomic<bool> panelDone{false}, stopDone{false};
        std::thread panel([&] { panelDone.store(engine.OpenControlPanel()); });
        bool entered = WaitForSingleObject(panelEntered, 3000) == WAIT_OBJECT_0;
        std::thread stop([&] { engine.Stop(); stopDone.store(true); });
        Sleep(450);
        Check(entered && !panelDone.load() && !stopDone.load() && !released.load(),
              "Open modal panel keeps its driver alive while stop is pending");
        SetEvent(closePanel);
        panel.join();
        stop.join();
        Check(panelDone.load() && stopDone.load() && released.load(), "Panel closure completes stop and releases driver");
        CloseHandle(closePanel);
        CloseHandle(panelEntered);
    }
};
}

int main() {
    CheckMultichannelDecode();
    osuasio::AsioBoundaryFixture::Run();
    return failures ? 1 : 0;
}
