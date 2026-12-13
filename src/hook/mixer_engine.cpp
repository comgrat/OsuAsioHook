#include "mixer_engine.h"
#include <mmsystem.h>
#include <algorithm>
#include <cmath>
#include <cstring>

namespace osuasio {

thread_local int tls_internalBassDepth = 0;

namespace {

static constexpr double kPi = 3.14159265358979323846;

// 4-point cubic Hermite (Catmull-Rom) interpolation
static inline float CubicHermite(float ym1, float y0, float y1, float y2, float t) {
    float c0 = y0;
    float c1 = 0.5f * (y1 - ym1);
    float c2 = ym1 - 2.5f * y0 + 2.0f * y1 - 0.5f * y2;
    float c3 = 0.5f * (y2 - ym1) + 1.5f * (y0 - y1);
    return ((c3 * t + c2) * t + c1) * t + c0;
}

// BASS linear balance pan law:
// pan = 0   -> L=1, R=1
// pan = -1  -> L=1, R=0
// pan = +1  -> L=0, R=1
static inline void ComputeBassPanGains(float vol, float pan, float& outL, float& outR) {
    if (vol < 0.0f) vol = 0.0f;
    if (pan < -1.0f) pan = -1.0f;
    if (pan > 1.0f) pan = 1.0f;
    outL = (pan > 0.0f) ? vol * (1.0f - pan) : vol;
    outR = (pan < 0.0f) ? vol * (1.0f + pan) : vol;
}

// Zero-latency transparent soft limiter: bit-exact linear below 0.92, smooth tanh knee to 1.0
static inline float SoftLimit(float x) {
    float ax = (x < 0.0f) ? -x : x;
    if (ax <= 0.92f) return x;
    float over = (ax - 0.92f) / 0.08f;
    float shaped = 0.92f + 0.08f * std::tanh(over);
    return (x < 0.0f) ? -shaped : shaped;
}

// Iterative radix-2 Cooley-Tukey FFT (in-place)
static void ComputeRadix2FFT(float* re, float* im, size_t n) {
    // Bit reversal
    size_t j = 0;
    for (size_t i = 0; i < n; ++i) {
        if (i < j) {
            std::swap(re[i], re[j]);
            std::swap(im[i], im[j]);
        }
        size_t m = n >> 1;
        while (m >= 1 && j >= m) {
            j -= m;
            m >>= 1;
        }
        j += m;
    }

    for (size_t len = 2; len <= n; len <<= 1) {
        double ang = -2.0 * kPi / static_cast<double>(len);
        float wlenRe = static_cast<float>(std::cos(ang));
        float wlenIm = static_cast<float>(std::sin(ang));
        size_t half = len >> 1;
        for (size_t i = 0; i < n; i += len) {
            float wRe = 1.0f;
            float wIm = 0.0f;
            for (size_t k = 0; k < half; ++k) {
                float uRe = re[i + k];
                float uIm = im[i + k];
                float vRe = re[i + k + half] * wRe - im[i + k + half] * wIm;
                float vIm = re[i + k + half] * wIm + im[i + k + half] * wRe;
                re[i + k] = uRe + vRe;
                im[i + k] = uIm + vIm;
                re[i + k + half] = uRe - vRe;
                im[i + k + half] = uIm - vIm;
                float nextWRe = wRe * wlenRe - wIm * wlenIm;
                wIm = wRe * wlenIm + wIm * wlenRe;
                wRe = nextWRe;
            }
        }
    }
}

} // namespace

// Control threads may wait for an in-flight buffer. The audio thread never waits.
class StreamMutation {
public:
    explicit StreamMutation(SRWLOCK& gate) : gate_(gate) { AcquireSRWLockExclusive(&gate_); }
    ~StreamMutation() { ReleaseSRWLockExclusive(&gate_); }
private:
    SRWLOCK& gate_;
};

class RenderAccess {
public:
    explicit RenderAccess(SRWLOCK& gate) : gate_(gate), acquired(TryAcquireSRWLockShared(&gate) != FALSE) {}
    ~RenderAccess() { if (acquired) ReleaseSRWLockShared(&gate_); }
private:
    SRWLOCK& gate_;
public:
    const bool acquired;
};

MixerEngine::MixerEngine() {
    InitializeCriticalSection(&assetCs_);
    InitializeCriticalSection(&voiceAllocCs_);
    InitializeCriticalSection(&streamTableCs_);

    LARGE_INTEGER freq{};
    QueryPerformanceFrequency(&freq);
    qpcInvFreq_ = (freq.QuadPart > 0) ? (1.0 / static_cast<double>(freq.QuadPart)) : 0.0;

    // Pre-allocate scratch buffers for up to 8192-sample ASIO buffers
    scratchMusL_.assign(8192, 0.0f);
    scratchMusR_.assign(8192, 0.0f);
    scratchSfxL_.assign(8192, 0.0f);
    scratchSfxR_.assign(8192, 0.0f);

    for (size_t i = 0; i < MAX_MUSIC_STREAMS; ++i) {
        InitializeCriticalSection(&streams_[i].decodeCs);
        streams_[i].decodeCsInit = true;
        streams_[i].ringL.assign(RING_FRAMES, 0.0f);
        streams_[i].ringR.assign(RING_FRAMES, 0.0f);
        streams_[i].ringBytePos.assign(RING_FRAMES, 0);
        streams_[i].tapL.reset(new std::atomic<float>[TAP_FRAMES]{});
        streams_[i].tapR.reset(new std::atomic<float>[TAP_FRAMES]{});
    }

    wakeDecoderEvent_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
}

MixerEngine::~MixerEngine() {
    if (processExiting_) return;
    StopThreads();
    ResetAllAudio();

    if (wakeDecoderEvent_) CloseHandle(wakeDecoderEvent_);
    for (size_t i = 0; i < MAX_MUSIC_STREAMS; ++i) {
        if (streams_[i].decodeCsInit) {
            DeleteCriticalSection(&streams_[i].decodeCs);
            streams_[i].decodeCsInit = false;
        }
    }
    DeleteCriticalSection(&streamTableCs_);
    DeleteCriticalSection(&voiceAllocCs_);
    DeleteCriticalSection(&assetCs_);
}

void MixerEngine::FastShutdownOnProcessExit() {
    processExiting_ = true;
    stopThreads_.store(true, std::memory_order_release);
}

void MixerEngine::StartThreads() {
    if (decoderThread_) return;
    if (!timerPeriodSet_) {
        if (timeBeginPeriod(1) == TIMERR_NOERROR) timerPeriodSet_ = true;
    }
    stopThreads_.store(false, std::memory_order_release);
    decoderThread_ = CreateThread(nullptr, 0, DecoderThreadProc, this, 0, nullptr);
    if (decoderThread_) {
        SetThreadPriority(decoderThread_, THREAD_PRIORITY_HIGHEST);
    }
}

void MixerEngine::StopThreads() {
    stopThreads_.store(true, std::memory_order_release);
    if (wakeDecoderEvent_) SetEvent(wakeDecoderEvent_);
    if (decoderThread_) {
        WaitForSingleObject(decoderThread_, 3000);
        CloseHandle(decoderThread_);
        decoderThread_ = nullptr;
    }
    if (timerPeriodSet_) {
        timeEndPeriod(1);
        timerPeriodSet_ = false;
    }
}

void MixerEngine::ResetAllAudio() {
    // Stop all virtual sample voices first
    EnterCriticalSection(&voiceAllocCs_);
    for (size_t i = 0; i < MAX_SAMPLE_VOICES; ++i) {
        voices_[i].state.store(BASS_ACTIVE_STOPPED, std::memory_order_release);
        voices_[i].asset.store(nullptr, std::memory_order_release);
        voices_[i].ownerSample.store(0, std::memory_order_release);
        voices_[i].handle.store(0, std::memory_order_release);
    }
    LeaveCriticalSection(&voiceAllocCs_);

    // Retire all sample assets safely
    EnterCriticalSection(&assetCs_);
    uint64_t ep = renderEpoch_.load(std::memory_order_acquire);
    for (auto& kv : assets_) {
        retiredAssets_.push_back({kv.second, ep});
    }
    assets_.clear();
    LeaveCriticalSection(&assetCs_);

    // Deactivate all music streams
    EnterCriticalSection(&streamTableCs_);
    for (size_t i = 0; i < MAX_MUSIC_STREAMS; ++i) {
        MusicStream& ms = streams_[i];
        EnterCriticalSection(&ms.decodeCs);
        StreamMutation mutation(ms.renderGate);
        ms.state.store(BASS_ACTIVE_STOPPED, std::memory_order_release);
        ms.seekGen.fetch_add(1, std::memory_order_acq_rel);
        ms.inUse.store(false, std::memory_order_release);
        ms.handle.store(0, std::memory_order_release);
        ms.sourceHandle = 0;
        ms.readIdx.store(0, std::memory_order_release);
        ms.writeIdx.store(0, std::memory_order_release);
        LeaveCriticalSection(&ms.decodeCs);
    }
    LeaveCriticalSection(&streamTableCs_);

    globalPaused_.store(false, std::memory_order_release);
}

void MixerEngine::TriggerTestTone() {
    testToneTrigger_.fetch_add(1, std::memory_order_acq_rel);
}

// Called by the render thread or with the stream's render gate held exclusively.
void MixerEngine::FreezeClock(MusicStream& ms) {
    ReadClock(ms);
    ms.clock.valid.store(false, std::memory_order_release);
}

void MixerEngine::SetGlobalPaused(bool paused) {
    EnterCriticalSection(&streamTableCs_);
    {
        // Finish the current buffer, then freeze each clock before publishing the pause.
        StreamMutation device(playbackGate_);
        if (paused && !IsGlobalPaused()) {
            for (auto& ms : streams_) {
                if (!ms.inUse.load()) continue;
                StreamMutation mutation(ms.renderGate);
                if (ms.state.load() == BASS_ACTIVE_PLAYING) FreezeClock(ms);
            }
        }
        globalPaused_.store(paused, std::memory_order_release);
    }
    LeaveCriticalSection(&streamTableCs_);
}

void MixerEngine::StopAllChannels() {
    EnterCriticalSection(&streamTableCs_);
    {
        StreamMutation device(playbackGate_);
        globalPaused_.store(true, std::memory_order_release);
        EnterCriticalSection(&voiceAllocCs_);
        for (auto& v : voices_) {
            v.state.store(BASS_ACTIVE_STOPPED);
            v.pendingSeekFrame.store(-1.0);
            v.approxFramePos.store(0);
            v.lastStateSeen = BASS_ACTIVE_STOPPED;
        }
        LeaveCriticalSection(&voiceAllocCs_);
        for (auto& ms : streams_) {
            if (!ms.inUse.load() || ms.state.load() == BASS_ACTIVE_STOPPED) continue;
            StreamStop(ms.handle.load());
            ms.rtLastState = BASS_ACTIVE_STOPPED;
        }
    }
    LeaveCriticalSection(&streamTableCs_);
}

// ============================================================================
// Sample Assets & Virtual Sample Channels
// ============================================================================

void MixerEngine::RegisterOrUpdateSample(HSAMPLE hSample) {
    if (!hSample || !bass_ || !bass_->SampleGetInfo || !bass_->SampleGetData) return;

    BASS_SAMPLE info{};
    {
        ScopedInternalBassCall guard;
        if (!bass_->SampleGetInfo(hSample, &info)) return;
    }

    auto asset = std::make_shared<SampleAsset>();
    asset->hSample = hSample;
    asset->origFreq = (info.freq > 0) ? info.freq : 44100;
    asset->origChans = (info.chans > 0) ? info.chans : 2;
    asset->origLengthBytes = info.length;
    asset->origRes = info.origres;
    asset->flags = info.flags;
    asset->maxPolyphony = (info.max > 0) ? info.max : 8;
    asset->defaultVol = info.volume;
    asset->defaultPan = info.pan;

    const bool is8Bit = (info.flags & BASS_SAMPLE_8BITS) != 0;
    const bool isFloat = (info.flags & BASS_SAMPLE_FLOAT) != 0;
    const size_t bytesPerSample = isFloat ? 4 : (is8Bit ? 1 : 2);
    const size_t bytesPerFrame = bytesPerSample * asset->origChans;

    if (info.length == 0 || bytesPerFrame == 0) {
        asset->isSilent = true;
        asset->numFrames = 0;
    } else {
        std::vector<uint8_t> raw(info.length, 0);
        BOOL gotData = FALSE;
        {
            ScopedInternalBassCall guard;
            gotData = bass_->SampleGetData(hSample, raw.data());
        }
        if (!gotData) {
            asset->isSilent = true;
            asset->numFrames = 0;
        } else {
            size_t frames = info.length / bytesPerFrame;
            asset->numFrames = frames;
            asset->isSilent = (frames == 0);

            // Guard-padded stereo float32: [0, 1] pre-guard, [2 .. frames+1] audio, [frames+2, frames+3] post-guard
            asset->pcmL.assign(frames + 4, 0.0f);
            asset->pcmR.assign(frames + 4, 0.0f);

            const DWORD ch = asset->origChans;
            if (isFloat) {
                const float* p = reinterpret_cast<const float*>(raw.data());
                for (size_t i = 0; i < frames; ++i) {
                    float l = p[i * ch];
                    float r = (ch >= 2) ? p[i * ch + 1] : l;
                    asset->pcmL[i + 2] = l;
                    asset->pcmR[i + 2] = r;
                }
            } else if (is8Bit) {
                const uint8_t* p = raw.data();
                for (size_t i = 0; i < frames; ++i) {
                    float l = (static_cast<int>(p[i * ch]) - 128) / 128.0f;
                    float r = (ch >= 2) ? ((static_cast<int>(p[i * ch + 1]) - 128) / 128.0f) : l;
                    asset->pcmL[i + 2] = l;
                    asset->pcmR[i + 2] = r;
                }
            } else {
                const int16_t* p = reinterpret_cast<const int16_t*>(raw.data());
                for (size_t i = 0; i < frames; ++i) {
                    float l = static_cast<float>(p[i * ch]) / 32768.0f;
                    float r = (ch >= 2) ? (static_cast<float>(p[i * ch + 1]) / 32768.0f) : l;
                    asset->pcmL[i + 2] = l;
                    asset->pcmR[i + 2] = r;
                }
            }

            // Fill guard samples cleanly for seamless cubic interpolation
            if (frames >= 2) {
                if (info.flags & BASS_SAMPLE_LOOP) {
                    asset->pcmL[0] = asset->pcmL[frames];
                    asset->pcmR[0] = asset->pcmR[frames];
                    asset->pcmL[1] = asset->pcmL[frames + 1];
                    asset->pcmR[1] = asset->pcmR[frames + 1];
                    asset->pcmL[frames + 2] = asset->pcmL[2];
                    asset->pcmR[frames + 2] = asset->pcmR[2];
                    asset->pcmL[frames + 3] = asset->pcmL[3];
                    asset->pcmR[frames + 3] = asset->pcmR[3];
                } else {
                    asset->pcmL[0] = 0.0f;
                    asset->pcmR[0] = 0.0f;
                    asset->pcmL[1] = asset->pcmL[2];
                    asset->pcmR[1] = asset->pcmR[2];
                    asset->pcmL[frames + 2] = 0.0f;
                    asset->pcmR[frames + 2] = 0.0f;
                    asset->pcmL[frames + 3] = 0.0f;
                    asset->pcmR[frames + 3] = 0.0f;
                }
            }
        }
    }

    EnterCriticalSection(&assetCs_);
    auto it = assets_.find(hSample);
    if (it != assets_.end()) {
        // Detach voices from old pointer before retiring
        const SampleAsset* oldPtr = it->second.get();
        for (size_t i = 0; i < MAX_SAMPLE_VOICES; ++i) {
            if (voices_[i].asset.load(std::memory_order_acquire) == oldPtr) {
                voices_[i].asset.store(asset.get(), std::memory_order_release);
            }
        }
        retiredAssets_.push_back({it->second, renderEpoch_.load(std::memory_order_acquire)});
    }
    assets_[hSample] = asset;
    LeaveCriticalSection(&assetCs_);
}

void MixerEngine::UnregisterSample(HSAMPLE hSample) {
    if (!hSample) return;

    EnterCriticalSection(&voiceAllocCs_);
    for (size_t i = 0; i < MAX_SAMPLE_VOICES; ++i) {
        if (voices_[i].ownerSample.load(std::memory_order_acquire) == hSample) {
            voices_[i].state.store(BASS_ACTIVE_STOPPED, std::memory_order_release);
            voices_[i].asset.store(nullptr, std::memory_order_release);
            voices_[i].ownerSample.store(0, std::memory_order_release);
            voices_[i].handle.store(0, std::memory_order_release);
        }
    }
    LeaveCriticalSection(&voiceAllocCs_);

    EnterCriticalSection(&assetCs_);
    auto it = assets_.find(hSample);
    if (it != assets_.end()) {
        retiredAssets_.push_back({it->second, renderEpoch_.load(std::memory_order_acquire)});
        assets_.erase(it);
    }
    LeaveCriticalSection(&assetCs_);
}

void MixerEngine::StopSampleVoices(HSAMPLE hSample) {
    if (!hSample) return;
    for (size_t i = 0; i < MAX_SAMPLE_VOICES; ++i) {
        if (voices_[i].ownerSample.load(std::memory_order_acquire) == hSample) {
            voices_[i].state.store(BASS_ACTIVE_STOPPED, std::memory_order_release);
        }
    }
}

HCHANNEL MixerEngine::AcquireSampleChannel(HSAMPLE hSample, BOOL onlynew) {
    if (!hSample) return 0;

    std::shared_ptr<SampleAsset> asset;
    EnterCriticalSection(&assetCs_);
    auto it = assets_.find(hSample);
    if (it != assets_.end()) asset = it->second;
    LeaveCriticalSection(&assetCs_);

    if (!asset) {
        // Try lazy registration in case sample was loaded before hook attached
        RegisterOrUpdateSample(hSample);
        EnterCriticalSection(&assetCs_);
        it = assets_.find(hSample);
        if (it != assets_.end()) asset = it->second;
        LeaveCriticalSection(&assetCs_);
        if (!asset) return 0;
    }

    EnterCriticalSection(&voiceAllocCs_);

    int chosenSlot = -1;
    DWORD activeForSample = 0;
    int stoppedSameSampleSlot = -1;
    int freeSlot = -1;
    int stoppedAnySlot = -1;
    int stealSameSampleSlot = -1;
    double bestStealMetric = -1.0;

    const bool overVol = (asset->flags & BASS_SAMPLE_OVER_VOL) != 0 && !(asset->flags & BASS_SAMPLE_OVER_POS);

    for (size_t i = 0; i < MAX_SAMPLE_VOICES; ++i) {
        SampleVoice& v = voices_[i];
        uint32_t h = v.handle.load(std::memory_order_relaxed);
        uint32_t st = v.state.load(std::memory_order_acquire);
        HSAMPLE own = v.ownerSample.load(std::memory_order_relaxed);

        if (h == 0) {
            if (freeSlot < 0) freeSlot = static_cast<int>(i);
            continue;
        }

        if (own == hSample) {
            if (st == BASS_ACTIVE_STOPPED) {
                if (stoppedSameSampleSlot < 0) stoppedSameSampleSlot = static_cast<int>(i);
            } else {
                ++activeForSample;
                double metric = overVol
                    ? (10.0 - static_cast<double>(v.volume.load(std::memory_order_relaxed)))
                    : static_cast<double>(v.approxFramePos.load(std::memory_order_relaxed));
                if (metric > bestStealMetric) {
                    bestStealMetric = metric;
                    stealSameSampleSlot = static_cast<int>(i);
                }
            }
        } else if (st == BASS_ACTIVE_STOPPED && !v.loop.load(std::memory_order_relaxed)) {
            if (stoppedAnySlot < 0) stoppedAnySlot = static_cast<int>(i);
        }
    }

    if (!onlynew && stoppedSameSampleSlot >= 0) {
        chosenSlot = stoppedSameSampleSlot;
    } else if (activeForSample < asset->maxPolyphony) {
        if (freeSlot >= 0) chosenSlot = freeSlot;
        else if (stoppedSameSampleSlot >= 0) chosenSlot = stoppedSameSampleSlot;
        else if (stoppedAnySlot >= 0) chosenSlot = stoppedAnySlot;
    }

    if (chosenSlot < 0) {
        // Polyphony limit reached or voice pool full: steal oldest/furthest voice of same sample
        if (stealSameSampleSlot >= 0) {
            chosenSlot = stealSameSampleSlot;
        } else if (freeSlot >= 0) {
            chosenSlot = freeSlot;
        } else if (stoppedAnySlot >= 0) {
            chosenSlot = stoppedAnySlot;
        } else {
            // Global pool exhausted (256 voices!): steal oldest non-looping voice
            uint64_t oldestOrder = UINT64_MAX;
            for (size_t i = 0; i < MAX_SAMPLE_VOICES; ++i) {
                if (!voices_[i].loop.load(std::memory_order_relaxed) && voices_[i].startOrder < oldestOrder) {
                    oldestOrder = voices_[i].startOrder;
                    chosenSlot = static_cast<int>(i);
                }
            }
            if (chosenSlot < 0) chosenSlot = 0;
        }
    }

    SampleVoice& dst = voices_[chosenSlot];
    // Pause audio thread from reading this voice while re-initializing
    dst.state.store(BASS_ACTIVE_STOPPED, std::memory_order_release);

    uint32_t gen = voiceGenCounter_++;
    if ((gen & 0xFFFFu) == 0) gen = voiceGenCounter_++;
    HCHANNEL newHandle = VIRTUAL_HANDLE_TAG | ((gen & 0xFFFFu) << 12) | static_cast<uint32_t>(chosenSlot + 1);

    dst.ownerSample.store(hSample, std::memory_order_relaxed);
    dst.asset.store(asset.get(), std::memory_order_release);
    dst.volume.store(asset->defaultVol, std::memory_order_relaxed);
    dst.pan.store(asset->defaultPan, std::memory_order_relaxed);
    dst.freq.store(static_cast<float>(asset->origFreq), std::memory_order_relaxed);
    dst.noRamp.store(0, std::memory_order_relaxed);
    dst.loop.store((asset->flags & BASS_SAMPLE_LOOP) != 0, std::memory_order_relaxed);
    dst.slidingVol.store(false, std::memory_order_relaxed);
    dst.pendingSeekFrame.store(-1.0, std::memory_order_relaxed);
    dst.approxFramePos.store(0, std::memory_order_relaxed);
    dst.resetPosFlag.fetch_add(1, std::memory_order_acq_rel);
    dst.startOrder = voiceStartSeq_++;
    dst.handle.store(newHandle, std::memory_order_release);

    LeaveCriticalSection(&voiceAllocCs_);
    return newHandle;
}

MixerEngine::SampleVoice* MixerEngine::LookupVoice(HCHANNEL ch) {
    if (!IsVirtualSampleChannel(ch)) return nullptr;
    size_t slot = static_cast<size_t>((ch & 0xFFFu) - 1);
    if (slot >= MAX_SAMPLE_VOICES) return nullptr;
    SampleVoice& v = voices_[slot];
    if (v.handle.load(std::memory_order_acquire) != ch) return nullptr;
    return &v;
}

BOOL MixerEngine::SampleChannelPlay(HCHANNEL ch, BOOL restart) {
    SampleVoice* v = LookupVoice(ch);
    if (!v) return FALSE;
    uint32_t cur = v->state.load(std::memory_order_acquire);
    if (restart || cur == BASS_ACTIVE_STOPPED) {
        if (restart) v->pendingSeekFrame.store(-1.0, std::memory_order_release);
        v->resetPosFlag.fetch_add(1, std::memory_order_acq_rel);
        v->approxFramePos.store(0, std::memory_order_relaxed);
        v->startOrder = voiceStartSeq_++;
    }
    v->state.store(BASS_ACTIVE_PLAYING, std::memory_order_release);
    return TRUE;
}

BOOL MixerEngine::SampleChannelPause(HCHANNEL ch) {
    SampleVoice* v = LookupVoice(ch);
    if (!v) return FALSE;
    uint32_t expected = BASS_ACTIVE_PLAYING;
    if (v->state.compare_exchange_strong(expected, BASS_ACTIVE_PAUSED, std::memory_order_acq_rel)) {
        return TRUE;
    }
    return (expected == BASS_ACTIVE_PAUSED) ? TRUE : FALSE;
}

BOOL MixerEngine::SampleChannelStop(HCHANNEL ch) {
    SampleVoice* v = LookupVoice(ch);
    if (!v) return FALSE;
    v->state.store(BASS_ACTIVE_STOPPED, std::memory_order_release);
    v->pendingSeekFrame.store(-1.0, std::memory_order_release);
    v->resetPosFlag.fetch_add(1, std::memory_order_acq_rel);
    v->approxFramePos.store(0, std::memory_order_relaxed);
    return TRUE;
}

DWORD MixerEngine::SampleChannelIsActive(HCHANNEL ch) {
    SampleVoice* v = LookupVoice(ch);
    if (!v) return BASS_ACTIVE_STOPPED;
    DWORD state = v->state.load(std::memory_order_acquire);
    return state == BASS_ACTIVE_PLAYING && IsGlobalPaused() ? BASS_ACTIVE_PAUSED_DEVICE : state;
}

BOOL MixerEngine::SampleChannelSetAttribute(HCHANNEL ch, DWORD attrib, float value) {
    SampleVoice* v = LookupVoice(ch);
    if (!v || !std::isfinite(value)) return FALSE;
    switch (attrib) {
    case BASS_ATTRIB_FREQ: {
        const SampleAsset* a = v->asset.load(std::memory_order_acquire);
        if (value <= 0.0f && a) value = static_cast<float>(a->origFreq);
        if (value < 100.0f) value = 100.0f;
        if (value > 400000.0f) value = 400000.0f;
        v->freq.store(value, std::memory_order_release);
        return TRUE;
    }
    case BASS_ATTRIB_VOL:
        if (value < 0.0f) value = 0.0f;
        v->slidingVol.store(false, std::memory_order_relaxed);
        v->volume.store(value, std::memory_order_release);
        return TRUE;
    case BASS_ATTRIB_PAN:
        if (value < -1.0f) value = -1.0f;
        if (value > 1.0f) value = 1.0f;
        v->pan.store(value, std::memory_order_release);
        return TRUE;
    case BASS_ATTRIB_NORAMP:
        v->noRamp.store(value >= 0.5f ? 1 : 0, std::memory_order_release);
        return TRUE;
    default:
        return TRUE;
    }
}

BOOL MixerEngine::SampleChannelGetAttribute(HCHANNEL ch, DWORD attrib, float* value) {
    SampleVoice* v = LookupVoice(ch);
    if (!v || !value) return FALSE;
    switch (attrib) {
    case BASS_ATTRIB_FREQ:
        *value = v->freq.load(std::memory_order_acquire);
        return TRUE;
    case BASS_ATTRIB_VOL:
        *value = v->volume.load(std::memory_order_acquire);
        return TRUE;
    case BASS_ATTRIB_PAN:
        *value = v->pan.load(std::memory_order_acquire);
        return TRUE;
    case BASS_ATTRIB_NORAMP:
        *value = static_cast<float>(v->noRamp.load(std::memory_order_acquire));
        return TRUE;
    default:
        *value = 0.0f;
        return FALSE;
    }
}

BOOL MixerEngine::SampleChannelSlideAttribute(HCHANNEL ch, DWORD attrib, float value, DWORD timeMs) {
    SampleVoice* v = LookupVoice(ch);
    if (!v || !std::isfinite(value)) return FALSE;
    if (attrib == BASS_ATTRIB_VOL) {
        if (timeMs == 0) return SampleChannelSetAttribute(ch, attrib, value);
        float cur = v->volume.load(std::memory_order_acquire);
        float target = (value < 0.0f) ? 0.0f : value;
        float rate = (target - cur) / (static_cast<float>(timeMs) * 0.001f);
        v->slideVolTarget.store(target, std::memory_order_relaxed);
        v->slideVolStepPerSec.store(rate, std::memory_order_relaxed);
        v->slidingVol.store(true, std::memory_order_release);
        return TRUE;
    }
    return SampleChannelSetAttribute(ch, attrib, value);
}

BOOL MixerEngine::SampleChannelIsSliding(HCHANNEL ch, DWORD attrib) {
    SampleVoice* v = LookupVoice(ch);
    if (!v) return FALSE;
    if (attrib == 0 || attrib == BASS_ATTRIB_VOL) {
        return v->slidingVol.load(std::memory_order_acquire) ? TRUE : FALSE;
    }
    return FALSE;
}

QWORD MixerEngine::SampleChannelGetLength(HCHANNEL ch, DWORD /*mode*/) {
    SampleVoice* v = LookupVoice(ch);
    if (!v) return static_cast<QWORD>(-1);
    const SampleAsset* a = v->asset.load(std::memory_order_acquire);
    if (!a) return 0;
    return static_cast<QWORD>(a->origLengthBytes);
}

QWORD MixerEngine::SampleChannelGetPosition(HCHANNEL ch, DWORD /*mode*/) {
    SampleVoice* v = LookupVoice(ch);
    if (!v) return static_cast<QWORD>(-1);
    const SampleAsset* a = v->asset.load(std::memory_order_acquire);
    if (!a || a->numFrames == 0) return 0;
    double bytesPerFrame = static_cast<double>(a->origLengthBytes) / static_cast<double>(a->numFrames);
    uint64_t f = v->approxFramePos.load(std::memory_order_relaxed);
    return static_cast<QWORD>(static_cast<double>(f) * bytesPerFrame);
}

BOOL MixerEngine::SampleChannelSetPosition(HCHANNEL ch, QWORD pos, DWORD /*mode*/) {
    SampleVoice* v = LookupVoice(ch);
    if (!v) return FALSE;
    const SampleAsset* a = v->asset.load(std::memory_order_acquire);
    if (!a || a->numFrames == 0) return TRUE;
    double bytesPerFrame = static_cast<double>(a->origLengthBytes) / static_cast<double>(a->numFrames);
    double targetFrame = (bytesPerFrame > 0.0) ? (static_cast<double>(pos) / bytesPerFrame) : 0.0;
    if (targetFrame < 0.0) targetFrame = 0.0;
    if (targetFrame >= static_cast<double>(a->numFrames)) targetFrame = static_cast<double>(a->numFrames - 1);
    v->pendingSeekFrame.store(targetFrame, std::memory_order_release);
    v->approxFramePos.store(static_cast<uint64_t>(targetFrame), std::memory_order_relaxed);
    return TRUE;
}

double MixerEngine::SampleChannelBytes2Seconds(HCHANNEL ch, QWORD pos) {
    SampleVoice* v = LookupVoice(ch);
    if (!v) return -1.0;
    const SampleAsset* a = v->asset.load(std::memory_order_acquire);
    if (!a || a->numFrames == 0 || a->origFreq == 0) return 0.0;
    double bytesPerSec = (static_cast<double>(a->origLengthBytes) / static_cast<double>(a->numFrames)) * static_cast<double>(a->origFreq);
    return (bytesPerSec > 0.0) ? (static_cast<double>(pos) / bytesPerSec) : 0.0;
}

QWORD MixerEngine::SampleChannelSeconds2Bytes(HCHANNEL ch, double pos) {
    SampleVoice* v = LookupVoice(ch);
    if (!v) return static_cast<QWORD>(-1);
    const SampleAsset* a = v->asset.load(std::memory_order_acquire);
    if (!a || a->numFrames == 0 || a->origFreq == 0) return 0;
    double bytesPerSec = (static_cast<double>(a->origLengthBytes) / static_cast<double>(a->numFrames)) * static_cast<double>(a->origFreq);
    return static_cast<QWORD>(pos * bytesPerSec);
}

BOOL MixerEngine::SampleChannelGetInfo(HCHANNEL ch, BASS_CHANNELINFO* info) {
    SampleVoice* v = LookupVoice(ch);
    if (!v || !info) return FALSE;
    const SampleAsset* a = v->asset.load(std::memory_order_acquire);
    if (!a) return FALSE;
    memset(info, 0, sizeof(BASS_CHANNELINFO));
    info->freq = a->origFreq;
    info->chans = a->origChans;
    info->flags = a->flags;
    if (v->loop.load(std::memory_order_relaxed)) info->flags |= BASS_SAMPLE_LOOP;
    else info->flags &= ~BASS_SAMPLE_LOOP;
    info->ctype = BASS_CTYPE_SAMPLE;
    info->origres = a->origRes;
    info->sample = a->hSample;
    return TRUE;
}

DWORD MixerEngine::SampleChannelFlags(HCHANNEL ch, DWORD flags, DWORD mask) {
    SampleVoice* v = LookupVoice(ch);
    if (!v) return static_cast<DWORD>(-1);
    if (mask & BASS_SAMPLE_LOOP) {
        v->loop.store((flags & BASS_SAMPLE_LOOP) != 0, std::memory_order_release);
    }
    const SampleAsset* a = v->asset.load(std::memory_order_acquire);
    DWORD cur = a ? a->flags : 0;
    if (v->loop.load(std::memory_order_relaxed)) cur |= BASS_SAMPLE_LOOP;
    else cur &= ~BASS_SAMPLE_LOOP;
    return cur;
}

// ============================================================================
// Music / Managed Decode Streams
// ============================================================================

bool MixerEngine::RegisterMusicStream(HSTREAM realHandle, DWORD originalUserFlags, bool isTempo, bool isReverse, HSTREAM sourceDecodeHandle) {
    if (!realHandle || !bass_) return false;

    BASS_CHANNELINFO info{};
    QWORD lenBytes = 0;
    QWORD oneSecBytes = 0;
    {
        ScopedInternalBassCall guard;
        if (!bass_->ChannelGetInfo(realHandle, &info)) return false;
        lenBytes = bass_->ChannelGetLength(realHandle, BASS_POS_BYTE);
        if (lenBytes == static_cast<QWORD>(-1)) lenBytes = 0;
        oneSecBytes = bass_->ChannelSeconds2Bytes(realHandle, 1.0);
        if (oneSecBytes == static_cast<QWORD>(-1)) oneSecBytes = 0;
    }

    DWORD freq = (info.freq > 0) ? info.freq : 44100;
    DWORD chans = (info.chans > 0) ? info.chans : 2;
    double bytesPerFrame = (oneSecBytes > 0)
        ? (static_cast<double>(oneSecBytes) / static_cast<double>(freq))
        : static_cast<double>(chans * ((info.flags & BASS_SAMPLE_FLOAT) ? 4 : ((info.flags & BASS_SAMPLE_8BITS) ? 1 : 2)));

    EnterCriticalSection(&streamTableCs_);
    int slot = -1;
    for (size_t i = 0; i < MAX_MUSIC_STREAMS; ++i) {
        if (!streams_[i].inUse.load(std::memory_order_acquire)) {
            slot = static_cast<int>(i);
            break;
        }
    }
    if (slot < 0) {
        LeaveCriticalSection(&streamTableCs_);
        return false;
    }

    MusicStream& ms = streams_[slot];
    EnterCriticalSection(&ms.decodeCs);
    StreamMutation mutation(ms.renderGate);
    ms.handle.store(realHandle, std::memory_order_relaxed);
    ms.sourceHandle = sourceDecodeHandle;
    ms.userFlags = originalUserFlags;
    ms.isTempo = isTempo;
    ms.isReverse = isReverse;
    ms.origFreq = freq;
    ms.origChans = chans;
    ms.sampleFlags = info.flags;
    ms.rtLastState = BASS_ACTIVE_STOPPED;
    ms.curGainL = ms.curGainR = ms.lastOutL = ms.lastOutR = 0.0f;
    ms.origBytesPerFrame = bytesPerFrame;
    ms.lengthBytes = lenBytes;

    ms.state.store(BASS_ACTIVE_STOPPED, std::memory_order_relaxed);
    ms.volume.store(1.0f, std::memory_order_relaxed);
    ms.pan.store(0.0f, std::memory_order_relaxed);
    ms.freq.store(static_cast<float>(freq), std::memory_order_relaxed);
    ms.tempoRatio.store(1.0f, std::memory_order_relaxed);
    ms.reverseDir.store(isReverse ? -1.0f : 1.0f, std::memory_order_relaxed);
    ms.noRamp.store(0, std::memory_order_relaxed);
    ms.loop.store((originalUserFlags & BASS_SAMPLE_LOOP) != 0, std::memory_order_relaxed);
    ms.slidingVol.store(false, std::memory_order_relaxed);

    ms.readIdx.store(0, std::memory_order_relaxed);
    ms.writeIdx.store(0, std::memory_order_relaxed);
    ms.eofReached.store(false, std::memory_order_relaxed);
    ms.playbackBytePos.store(0, std::memory_order_relaxed);
    ms.tapWriteIdx.store(0, std::memory_order_relaxed);
    std::fill_n(ms.tapL.get(), TAP_FRAMES, 0.0f);
    std::fill_n(ms.tapR.get(), TAP_FRAMES, 0.0f);

    uint32_t nextGen = ms.seekGen.fetch_add(1, std::memory_order_acq_rel) + 1;
    ms.clock.valid = false;
    ms.activeGen.store(nextGen, std::memory_order_release);
    ms.inUse.store(true, std::memory_order_release);
    LeaveCriticalSection(&ms.decodeCs);

    LeaveCriticalSection(&streamTableCs_);
    return true;
}

MixerEngine::MusicStream* MixerEngine::LookupStream(HSTREAM h) {
    if (!h) return nullptr;
    for (size_t i = 0; i < MAX_MUSIC_STREAMS; ++i) {
        if (streams_[i].inUse.load(std::memory_order_acquire) &&
            streams_[i].handle.load(std::memory_order_relaxed) == h) {
            return &streams_[i];
        }
    }
    return nullptr;
}

bool MixerEngine::IsManagedStream(DWORD handle) {
    return LookupStream(handle) != nullptr;
}

void MixerEngine::UnregisterMusicStream(HSTREAM realHandle) {
    EnterCriticalSection(&streamTableCs_);
    MusicStream* ms = LookupStream(realHandle);
    if (ms) {
        EnterCriticalSection(&ms->decodeCs);
        StreamMutation mutation(ms->renderGate);
        ms->state.store(BASS_ACTIVE_STOPPED, std::memory_order_release);
        ms->seekGen.fetch_add(1, std::memory_order_acq_rel);
        ms->inUse.store(false, std::memory_order_release);
        ms->handle.store(0, std::memory_order_release);
        LeaveCriticalSection(&ms->decodeCs);
    }
    LeaveCriticalSection(&streamTableCs_);
}

bool MixerEngine::PrefillStreamLocked(MusicStream& ms, size_t maxFramesToDecode) {
    if (!bass_ || !bass_->ChannelGetData || !bass_->ChannelGetPosition) return false;
    HSTREAM h = ms.handle.load(std::memory_order_relaxed);
    if (!h) return false;

    uint64_t w = ms.writeIdx.load(std::memory_order_relaxed);
    uint64_t r = ms.readIdx.load(std::memory_order_acquire);
    uint64_t used = (w >= r) ? (w - r) : 0;
    // Keep at most ~3072 frames ahead (~69ms) to leave plenty of headroom and keep memory hot
    static constexpr size_t TARGET_FILL = 3072;
    if (used >= TARGET_FILL) return false;

    size_t want = TARGET_FILL - static_cast<size_t>(used);
    if (want > maxFramesToDecode) want = maxFramesToDecode;

    const DWORD chans = ms.origChans;
    // The decoder may return more than eight channels. Reserve at least one complete frame.
    float local[1024];
    std::vector<float> wideFrame;
    if (chans > 1024) wideFrame.resize(chans);
    float* tmp = wideFrame.empty() ? local : wideFrame.data();
    const size_t chunkLimit = wideFrame.empty() ? std::min<size_t>(256, 1024 / chans) : 1;

    const uint64_t initialWrite = w;
    if (!w) ms.loopBufferedUntil.store(0, std::memory_order_relaxed);
    bool rewound = false;
    while (want > 0 && !ms.eofReached.load(std::memory_order_relaxed)) {
        const bool looping = ms.loop.load(std::memory_order_acquire) || rewound;
        size_t chunkFrames = std::min(want, chunkLimit);
        DWORD reqBytes = static_cast<DWORD>(chunkFrames * chans * sizeof(float));

        QWORD posBefore = 0;
        QWORD posAfter = 0;
        DWORD gotBytes = 0;
        {
            ScopedInternalBassCall guard;
            posBefore = bass_->ChannelGetPosition(h, BASS_POS_BYTE);
            if (posBefore == static_cast<QWORD>(-1)) posBefore = ms.playbackBytePos.load(std::memory_order_relaxed);
            gotBytes = bass_->ChannelGetData(h, tmp, reqBytes | BASS_DATA_FLOAT);
            posAfter = bass_->ChannelGetPosition(h, BASS_POS_BYTE);
            if (posAfter == static_cast<QWORD>(-1)) posAfter = posBefore;
        }

        if (gotBytes == static_cast<DWORD>(-1) || gotBytes == 0) {
            ScopedInternalBassCall guard;
            // A push or network decoder can still be playing while starved for input.
            if (!gotBytes && bass_->ChannelIsActive && bass_->ChannelIsActive(h) == BASS_ACTIVE_PLAYING) break;
            // Some empty streams accept every seek. Require progress before retrying.
            if (!rewound && ms.loop.load(std::memory_order_relaxed) && bass_->ChannelSetPosition &&
                bass_->ChannelSetPosition(h, 0, BASS_POS_BYTE)) {
                rewound = true;
                continue;
            }
            ms.eofReached.store(true, std::memory_order_release);
            break;
        }

        size_t gotFrames = gotBytes / (chans * sizeof(float));
        if (gotFrames == 0 || gotBytes > reqBytes) {
            ms.eofReached.store(true, std::memory_order_release);
            break;
        }
        rewound = false;

        // Compute per-frame byte position interpolation across this chunk
        double stepBytes = ms.origBytesPerFrame * static_cast<double>(ms.tempoRatio.load(std::memory_order_relaxed))
                           * static_cast<double>(ms.reverseDir.load(std::memory_order_relaxed));
        if (gotFrames > 0) {
            int64_t delta = static_cast<int64_t>(posAfter) - static_cast<int64_t>(posBefore);
            // If no loop wrap occurred inside this chunk, use exact BASS reported delta
            if ((!ms.isReverse && delta >= 0 && static_cast<uint64_t>(delta) < (ms.lengthBytes / 2 + 65536)) ||
                (ms.isReverse && delta <= 0 && static_cast<uint64_t>(-delta) < (ms.lengthBytes / 2 + 65536))) {
                stepBytes = static_cast<double>(delta) / static_cast<double>(gotFrames);
            }
        }

        for (size_t i = 0; i < gotFrames; ++i) {
            size_t idx = static_cast<size_t>((w + i) & RING_MASK);
            float l = tmp[i * chans];
            float rSamp = (chans >= 2) ? tmp[i * chans + 1] : l;
            ms.ringL[idx] = l;
            ms.ringR[idx] = rSamp;

            double bp = static_cast<double>(posBefore) + stepBytes * static_cast<double>(i);
            if (ms.lengthBytes > 0) {
                if (bp < 0.0) bp = 0.0;
                if (bp >= static_cast<double>(ms.lengthBytes)) {
                    bp = std::fmod(bp, static_cast<double>(ms.lengthBytes));
                }
            } else if (bp < 0.0) {
                bp = 0.0;
            }
            ms.ringBytePos[idx] = static_cast<uint64_t>(bp);
        }

        w += gotFrames;
        // Queued frames can still contain a wrap after the caller disables looping.
        if (looping) ms.loopBufferedUntil.store(w, std::memory_order_release);
        ms.writeIdx.store(w, std::memory_order_release);
        want = (gotFrames < want) ? (want - gotFrames) : 0;
    }
    return w != initialWrite;
}

BOOL MixerEngine::StreamPlay(HSTREAM h, BOOL restart) {
    MusicStream* ms = LookupStream(h);
    if (!ms) return FALSE;

    EnterCriticalSection(&ms->decodeCs);
    StreamMutation mutation(ms->renderGate);
    uint32_t curState = ms->state.load(std::memory_order_acquire);
    // A seek can prefetch the entire remaining tail before playback starts.
    bool needReset = restart || (curState == BASS_ACTIVE_STOPPED && ms->eofReached.load() &&
                                 ms->readIdx.load() == ms->writeIdx.load());

    if (needReset) {
        uint32_t gen = ms->seekGen.fetch_add(1, std::memory_order_acq_rel) + 1;
        {
            ScopedInternalBassCall guard;
            if (bass_ && bass_->ChannelSetPosition) {
                bass_->ChannelSetPosition(h, 0, BASS_POS_BYTE);
            }
        }
        ms->readIdx.store(0, std::memory_order_relaxed);
        ms->writeIdx.store(0, std::memory_order_relaxed);
        ms->tapWriteIdx.store(0, std::memory_order_release);
        ms->eofReached.store(false, std::memory_order_relaxed);
        ms->playbackBytePos.store(0, std::memory_order_relaxed);
        ms->clock.valid.store(false, std::memory_order_release);
        PrefillStreamLocked(*ms, 1024);
        ms->activeGen.store(gen, std::memory_order_release);
    } else if (curState != BASS_ACTIVE_PLAYING) {
        // Ensure ring buffer has fresh audio ready immediately on play/resume
        PrefillStreamLocked(*ms, 1024);
    }

    ms->state.store(BASS_ACTIVE_PLAYING, std::memory_order_release);
    LeaveCriticalSection(&ms->decodeCs);

    if (wakeDecoderEvent_) SetEvent(wakeDecoderEvent_);
    return TRUE;
}

BOOL MixerEngine::StreamPause(HSTREAM h) {
    MusicStream* ms = LookupStream(h);
    if (!ms) return FALSE;

    EnterCriticalSection(&ms->decodeCs);
    StreamMutation mutation(ms->renderGate);
    uint32_t cur = ms->state.load(std::memory_order_acquire);
    if (cur == BASS_ACTIVE_PLAYING) {
        FreezeClock(*ms);
        ms->state.store(BASS_ACTIVE_PAUSED, std::memory_order_release);
        LeaveCriticalSection(&ms->decodeCs);
        return TRUE;
    }
    LeaveCriticalSection(&ms->decodeCs);
    return (cur == BASS_ACTIVE_PAUSED) ? TRUE : FALSE;
}

BOOL MixerEngine::StreamStop(HSTREAM h) {
    MusicStream* ms = LookupStream(h);
    if (!ms) return FALSE;

    EnterCriticalSection(&ms->decodeCs);
    StreamMutation mutation(ms->renderGate);
    ms->state.store(BASS_ACTIVE_STOPPED, std::memory_order_release);
    uint32_t gen = ms->seekGen.fetch_add(1, std::memory_order_acq_rel) + 1;
    {
        ScopedInternalBassCall guard;
        if (bass_ && bass_->ChannelSetPosition) {
            bass_->ChannelSetPosition(h, 0, BASS_POS_BYTE);
        }
    }
    ms->readIdx.store(0, std::memory_order_relaxed);
    ms->writeIdx.store(0, std::memory_order_relaxed);
    ms->tapWriteIdx.store(0, std::memory_order_release);
    ms->eofReached.store(false, std::memory_order_relaxed);
    ms->playbackBytePos.store(0, std::memory_order_relaxed);
    ms->clock.valid.store(false, std::memory_order_release);
    ms->activeGen.store(gen, std::memory_order_release);
    LeaveCriticalSection(&ms->decodeCs);
    return TRUE;
}

DWORD MixerEngine::StreamIsActive(HSTREAM h) {
    MusicStream* ms = LookupStream(h);
    if (!ms) return BASS_ACTIVE_STOPPED;
    DWORD state = ms->state.load(std::memory_order_acquire);
    if (state != BASS_ACTIVE_PLAYING) return state;
    if (IsGlobalPaused()) return BASS_ACTIVE_PAUSED_DEVICE;
    if (!ms->eofReached.load() && ms->readIdx.load() == ms->writeIdx.load()) return BASS_ACTIVE_STALLED;
    return BASS_ACTIVE_PLAYING;
}

QWORD MixerEngine::StreamGetPosition(HSTREAM h, DWORD mode) {
    MusicStream* ms = LookupStream(h);
    if (!ms) return static_cast<QWORD>(-1);

    // If caller explicitly asks for raw BASS_POS_DECODE or non-byte mode, ask BASS directly
    if ((mode & BASS_POS_DECODE) || (mode & 0xFFFFu) != BASS_POS_BYTE) {
        if (bass_ && bass_->ChannelGetPosition) {
            ScopedInternalBassCall guard;
            return bass_->ChannelGetPosition(h, mode);
        }
        return ms->playbackBytePos.load(std::memory_order_acquire);
    }

    // Never let a reader from the previous seek advance the new cursor. Control
    // operations hold this gate exclusively. A busy control thread needn't block us.
    RenderAccess access(ms->renderGate);
    if (!ms->inUse.load() || ms->handle.load() != h) return static_cast<QWORD>(-1);
    if (!access.acquired) return ms->playbackBytePos.load(std::memory_order_acquire);
    return ReadClock(*ms);
}

QWORD MixerEngine::UpdateCursor(MusicStream& ms, QWORD previous, double bytes, bool forward) {
    if (bytes < 0.0) bytes = 0.0;
    if (ms.lengthBytes && bytes > static_cast<double>(ms.lengthBytes)) {
        bytes = static_cast<double>(ms.lengthBytes);
    }
    const QWORD next = static_cast<QWORD>(bytes);
    // A competing reader or a new buffer wins without spinning on the audio
    // thread. Never retry a stale estimate against a new cursor after a wrap.
    if (forward ? next <= previous : next >= previous) return previous;
    return ms.playbackBytePos.compare_exchange_strong(previous, next) ? next : previous;
}

// Called with renderGate held. Seeking, restarting and changing tempo all
// invalidate the snapshot and reset the cursor under the exclusive gate.
QWORD MixerEngine::ReadClock(MusicStream& ms) {
    if (ms.state.load(std::memory_order_acquire) != BASS_ACTIVE_PLAYING || IsGlobalPaused()) {
        return ms.playbackBytePos.load(std::memory_order_acquire);
    }

    for (int attempt = 0; attempt < 8; ++attempt) {
        const uint32_t seq = ms.clock.seq.load(std::memory_order_acquire);
        if (seq & 1u) continue;
        if (!ms.clock.valid.load(std::memory_order_acquire)) break;
        const double start = ms.clock.bytePos.load();
        const int64_t qpc = ms.clock.qpcTimestamp.load();
        const double rate = ms.clock.bytesPerSec.load();
        const double duration = ms.clock.durationSec.load();
        QWORD previous = ms.playbackBytePos.load(std::memory_order_acquire);
        if (seq != ms.clock.seq.load(std::memory_order_acquire)) continue;

        LARGE_INTEGER now{};
        QueryPerformanceCounter(&now);
        const double dt = std::clamp((now.QuadPart - qpc) * qpcInvFreq_, 0.0, duration);
        return UpdateCursor(ms, previous, start + dt * rate, rate >= 0.0);
    }
    // The writer may be preempted with an odd sequence. Use the live cursor,
    // never the initial seek target or an extrapolation through a decoder stall.
    return ms.playbackBytePos.load(std::memory_order_acquire);
}

BOOL MixerEngine::StreamSetPosition(HSTREAM h, QWORD pos, DWORD mode) {
    MusicStream* ms = LookupStream(h);
    if (!ms || !bass_ || !bass_->ChannelSetPosition) return FALSE;

    EnterCriticalSection(&ms->decodeCs);
    StreamMutation mutation(ms->renderGate);

    BOOL ok = FALSE;
    QWORD actualBytePos = pos;
    {
        ScopedInternalBassCall guard;
        ok = bass_->ChannelSetPosition(h, pos, mode);
        if (ok && bass_->ChannelGetPosition) {
            QWORD p = bass_->ChannelGetPosition(h, BASS_POS_BYTE);
            if (p != static_cast<QWORD>(-1)) actualBytePos = p;
        }
    }

    if (!ok) {
        LeaveCriticalSection(&ms->decodeCs);
        return FALSE;
    }
    uint32_t gen = ms->seekGen.fetch_add(1, std::memory_order_acq_rel) + 1;
    ms->readIdx.store(0, std::memory_order_relaxed);
    ms->writeIdx.store(0, std::memory_order_relaxed);
    ms->tapWriteIdx.store(0, std::memory_order_release);
    ms->eofReached.store(false, std::memory_order_relaxed);
    ms->playbackBytePos.store(actualBytePos, std::memory_order_release);
    ms->clock.valid.store(false, std::memory_order_release);

    PrefillStreamLocked(*ms, 1024);
    ms->activeGen.store(gen, std::memory_order_release);
    LeaveCriticalSection(&ms->decodeCs);

    if (wakeDecoderEvent_) SetEvent(wakeDecoderEvent_);
    return ok;
}

BOOL MixerEngine::StreamSetAttribute(HSTREAM h, DWORD attrib, float value) {
    MusicStream* ms = LookupStream(h);
    if (!ms || !std::isfinite(value)) return FALSE;

    switch (attrib) {
    case BASS_ATTRIB_VOL:
        if (value < 0.0f) value = 0.0f;
        ms->slidingVol.store(false, std::memory_order_relaxed);
        ms->volume.store(value, std::memory_order_release);
        return TRUE;
    case BASS_ATTRIB_PAN:
        if (value < -1.0f) value = -1.0f;
        if (value > 1.0f) value = 1.0f;
        ms->pan.store(value, std::memory_order_release);
        return TRUE;
    case BASS_ATTRIB_FREQ: {
        float f = (value <= 0.0f) ? static_cast<float>(ms->origFreq) : value;
        if (f < 100.0f) f = 100.0f;
        if (f > 400000.0f) f = 400000.0f;
        ms->freq.store(f, std::memory_order_release);
        // Also mirror to real BASS so BASS_ChannelGetAttribute stays consistent
        if (bass_ && bass_->ChannelSetAttribute) {
            ScopedInternalBassCall guard;
            bass_->ChannelSetAttribute(h, attrib, f);
        }
        return TRUE;
    }
    case BASS_ATTRIB_NORAMP:
        ms->noRamp.store(value >= 0.5f ? 1 : 0, std::memory_order_release);
        return TRUE;
    case BASS_ATTRIB_TEMPO:
    case BASS_ATTRIB_TEMPO_PITCH:
    case BASS_ATTRIB_TEMPO_FREQ:
    case BASS_ATTRIB_TEMPO_OPTION_USE_AA_FILTER:
    case BASS_ATTRIB_TEMPO_OPTION_AA_FILTER_LENGTH:
    case BASS_ATTRIB_TEMPO_OPTION_USE_QUICKALGO:
    case BASS_ATTRIB_TEMPO_OPTION_SEQUENCE_MS:
    case BASS_ATTRIB_TEMPO_OPTION_SEEKWINDOW_MS:
    case BASS_ATTRIB_TEMPO_OPTION_OVERLAP_MS:
    case BASS_ATTRIB_TEMPO_OPTION_PREVENT_CLICK:
    case BASS_ATTRIB_REVERSE_DIR: {
        EnterCriticalSection(&ms->decodeCs);
        BOOL ok = FALSE;
        bool rateChanged = false;
        float oldRatio = ms->tempoRatio.load(std::memory_order_relaxed);
        {
            ScopedInternalBassCall guard;
            if (bass_ && bass_->ChannelSetAttribute) {
                ok = bass_->ChannelSetAttribute(h, attrib, value);
            }
            if (ms->isTempo && bass_ && bass_->FX_TempoGetRateRatio) {
                float rr = bass_->FX_TempoGetRateRatio(h);
                if (rr > 0.01f && rr < 20.0f) {
                    if (std::fabs(rr - oldRatio) > 1e-4f) rateChanged = true;
                    ms->tempoRatio.store(rr, std::memory_order_release);
                }
            }
        }
        if (ok && attrib == BASS_ATTRIB_REVERSE_DIR) {
            float newDir = (value < 0.0f) ? -1.0f : 1.0f;
            if (newDir != ms->reverseDir.load(std::memory_order_relaxed)) rateChanged = true;
            ms->reverseDir.store(newDir, std::memory_order_release);
        }
        if (rateChanged && (attrib == BASS_ATTRIB_TEMPO || attrib == BASS_ATTRIB_TEMPO_PITCH || attrib == BASS_ATTRIB_TEMPO_FREQ || attrib == BASS_ATTRIB_REVERSE_DIR)) {
            StreamMutation mutation(ms->renderGate);
            // Flush pre-decoded frames at the old tempo so DT/HT/speed changes take effect instantly
            QWORD curPos = ReadClock(*ms);
            uint32_t gen = ms->seekGen.fetch_add(1, std::memory_order_acq_rel) + 1;
            if (curPos != static_cast<QWORD>(-1) && bass_ && bass_->ChannelSetPosition) {
                ScopedInternalBassCall guard;
                bass_->ChannelSetPosition(h, curPos, BASS_POS_BYTE);
            }
            ms->readIdx.store(0, std::memory_order_relaxed);
            ms->writeIdx.store(0, std::memory_order_relaxed);
            ms->tapWriteIdx.store(0, std::memory_order_release);
            ms->eofReached.store(false, std::memory_order_relaxed);
            if (curPos != static_cast<QWORD>(-1)) {
                ms->playbackBytePos.store(curPos, std::memory_order_release);
            }
            ms->clock.valid.store(false, std::memory_order_release);
            PrefillStreamLocked(*ms, 1024);
            ms->activeGen.store(gen, std::memory_order_release);
        }
        LeaveCriticalSection(&ms->decodeCs);
        return ok;
    }
    default:
        if (bass_ && bass_->ChannelSetAttribute) {
            ScopedInternalBassCall guard;
            return bass_->ChannelSetAttribute(h, attrib, value);
        }
        return TRUE;
    }
}

BOOL MixerEngine::StreamGetAttribute(HSTREAM h, DWORD attrib, float* value) {
    MusicStream* ms = LookupStream(h);
    if (!ms || !value) return FALSE;
    switch (attrib) {
    case BASS_ATTRIB_VOL:
        *value = ms->volume.load(std::memory_order_acquire);
        return TRUE;
    case BASS_ATTRIB_PAN:
        *value = ms->pan.load(std::memory_order_acquire);
        return TRUE;
    case BASS_ATTRIB_FREQ:
        *value = ms->freq.load(std::memory_order_acquire);
        return TRUE;
    case BASS_ATTRIB_NORAMP:
        *value = static_cast<float>(ms->noRamp.load(std::memory_order_acquire));
        return TRUE;
    default:
        if (bass_ && bass_->ChannelGetAttribute) {
            ScopedInternalBassCall guard;
            return bass_->ChannelGetAttribute(h, attrib, value);
        }
        return FALSE;
    }
}

BOOL MixerEngine::StreamSlideAttribute(HSTREAM h, DWORD attrib, float value, DWORD timeMs) {
    MusicStream* ms = LookupStream(h);
    if (!ms || !std::isfinite(value)) return FALSE;
    if (attrib == BASS_ATTRIB_VOL) {
        if (timeMs == 0) return StreamSetAttribute(h, attrib, value);
        float cur = ms->volume.load(std::memory_order_acquire);
        float target = (value < 0.0f) ? 0.0f : value;
        float rate = (target - cur) / (static_cast<float>(timeMs) * 0.001f);
        ms->slideVolTarget.store(target, std::memory_order_relaxed);
        ms->slideVolStepPerSec.store(rate, std::memory_order_relaxed);
        ms->slidingVol.store(true, std::memory_order_release);
        return TRUE;
    }
    return StreamSetAttribute(h, attrib, value);
}

BOOL MixerEngine::StreamIsSliding(HSTREAM h, DWORD attrib) {
    MusicStream* ms = LookupStream(h);
    if (!ms) return FALSE;
    if (attrib == 0 || attrib == BASS_ATTRIB_VOL) {
        return ms->slidingVol.load(std::memory_order_acquire) ? TRUE : FALSE;
    }
    return FALSE;
}

BOOL MixerEngine::StreamGetInfo(HSTREAM h, BASS_CHANNELINFO* info) {
    MusicStream* ms = LookupStream(h);
    if (!ms || !info || !bass_ || !bass_->ChannelGetInfo) return FALSE;
    BOOL ok = FALSE;
    {
        ScopedInternalBassCall guard;
        ok = bass_->ChannelGetInfo(h, info);
    }
    if (ok) {
        // Hide our internally injected BASS_STREAM_DECODE flag from osu!
        if (!(ms->userFlags & BASS_STREAM_DECODE)) {
            info->flags &= ~BASS_STREAM_DECODE;
        }
        if (ms->loop.load(std::memory_order_relaxed)) info->flags |= BASS_SAMPLE_LOOP;
        else info->flags &= ~BASS_SAMPLE_LOOP;
    }
    return ok;
}

DWORD MixerEngine::StreamFlags(HSTREAM h, DWORD flags, DWORD mask) {
    MusicStream* ms = LookupStream(h);
    if (!ms || !bass_ || !bass_->ChannelFlags) return static_cast<DWORD>(-1);
    DWORD res = 0;
    {
        ScopedInternalBassCall guard;
        // Never allow caller to clear our internal BASS_STREAM_DECODE
        DWORD safeMask = mask & ~BASS_STREAM_DECODE;
        res = bass_->ChannelFlags(h, flags & safeMask, safeMask);
    }
    if (res == static_cast<DWORD>(-1)) return res;
    if (mask & BASS_SAMPLE_LOOP) ms->loop.store((res & BASS_SAMPLE_LOOP) != 0, std::memory_order_release);
    if (!(ms->userFlags & BASS_STREAM_DECODE)) {
        res &= ~BASS_STREAM_DECODE;
    }
    return res;
}

// Non-destructive level meter for osu! menu beat glow / snow / visualizer
DWORD MixerEngine::StreamGetLevel(HSTREAM h) {
    MusicStream* ms = LookupStream(h);
    if (!ms) return static_cast<DWORD>(-1);
    if (ms->state.load(std::memory_order_acquire) != BASS_ACTIVE_PLAYING || globalPaused_.load(std::memory_order_acquire)) {
        return 0;
    }

    uint64_t w = ms->tapWriteIdx.load(std::memory_order_acquire);
    double sr = ms->tapSampleRate.load(std::memory_order_relaxed);
    size_t window = static_cast<size_t>(sr * 0.02); // 20 ms BASS standard window
    if (window < 64) window = 64;
    if (window > TAP_FRAMES) window = TAP_FRAMES;
    if (w < window) window = static_cast<size_t>(w);

    float maxL = 0.0f, maxR = 0.0f;
    for (size_t i = 0; i < window; ++i) {
        size_t idx = static_cast<size_t>((w - 1 - i) & TAP_MASK);
        float al = std::fabs(ms->tapL[idx].load(std::memory_order_relaxed));
        float ar = std::fabs(ms->tapR[idx].load(std::memory_order_relaxed));
        if (al > maxL) maxL = al;
        if (ar > maxR) maxR = ar;
    }
    uint32_t lvL = static_cast<uint32_t>(std::min(maxL, 1.0f) * 32768.0f);
    uint32_t lvR = static_cast<uint32_t>(std::min(maxR, 1.0f) * 32768.0f);
    if (lvL > 32768) lvL = 32768;
    if (lvR > 32768) lvR = 32768;
    return (lvR << 16) | lvL;
}

BOOL MixerEngine::StreamGetLevelEx(HSTREAM h, float* levels, float lengthSec, DWORD flags) {
    MusicStream* ms = LookupStream(h);
    if (!ms || !levels || !(lengthSec > 0 && lengthSec <= 1)) return FALSE;
    constexpr DWORD mono = 1, stereo = 2, rms = 4, volPan = 8;
    if ((flags & (mono | stereo)) == (mono | stereo)) return FALSE;
    // The playback tap carries the stereo output pair. Do not claim per-channel
    // readings for source channels that are not routed to the output.
    if (ms->origChans > 2 && !(flags & (mono | stereo))) return FALSE;
    const bool single = (flags & mono) || (ms->origChans == 1 && !(flags & stereo));
    levels[0] = 0;
    if (!single) levels[1] = 0;
    if (ms->state.load(std::memory_order_acquire) != BASS_ACTIVE_PLAYING || IsGlobalPaused()) return TRUE;

    const uint64_t w = ms->tapWriteIdx.load(std::memory_order_acquire);
    const size_t frames = std::min<size_t>(TAP_FRAMES, static_cast<size_t>(ms->tapSampleRate.load() * lengthSec));
    const size_t count = static_cast<size_t>(std::min<uint64_t>(w, frames));
    if (!count) return TRUE;
    float gainL = 1, gainR = 1;
    if (flags & volPan) ComputeBassPanGains(ms->volume.load(), ms->pan.load(), gainL, gainR);
    double left = 0, right = 0;
    for (size_t i = 0; i < count; ++i) {
        size_t idx = static_cast<size_t>(w - 1 - i) & TAP_MASK;
        double l = ms->tapL[idx].load(std::memory_order_relaxed) * gainL;
        double r = ms->tapR[idx].load(std::memory_order_relaxed) * gainR;
        if (flags & rms) {
            left += l * l;
            right += r * r;
        } else {
            left = std::max(left, std::fabs(l));
            right = std::max(right, std::fabs(r));
        }
    }
    if (single) {
        levels[0] = static_cast<float>((flags & rms) ? std::sqrt((left + right) / (2 * count)) : std::max(left, right));
    } else {
        levels[0] = static_cast<float>((flags & rms) ? std::sqrt(left / count) : left);
        levels[1] = static_cast<float>((flags & rms) ? std::sqrt(right / count) : right);
    }
    return TRUE;
}

// Non-destructive FFT / PCM tap for osu! main menu equalizer (NEVER consumes decoder stream!)
DWORD MixerEngine::StreamGetData(HSTREAM h, void* buffer, DWORD length) {
    MusicStream* ms = LookupStream(h);
    if (!ms) return static_cast<DWORD>(-1);

    if (length == BASS_DATA_AVAILABLE) {
        uint64_t w = ms->writeIdx.load(std::memory_order_acquire);
        uint64_t r = ms->readIdx.load(std::memory_order_acquire);
        uint64_t avail = (w > r) ? (w - r) : 0;
        return static_cast<DWORD>(avail * ms->origBytesPerFrame);
    }

    if (!buffer) return 0;

    // Handle FFT requests (e.g. BASS_DATA_FFT2048 = 0x80000003)
    if (length & 0x80000000u) {
        DWORD fftCode = length & 0x0Fu;
        if (fftCode > 7) return static_cast<DWORD>(-1);
        const size_t fftSize = 256u << fftCode;

        const size_t numBins = fftSize / 2;
        float* out = static_cast<float*>(buffer);

        if (ms->state.load(std::memory_order_acquire) != BASS_ACTIVE_PLAYING || globalPaused_.load(std::memory_order_acquire)) {
            memset(out, 0, numBins * sizeof(float));
            return static_cast<DWORD>(numBins * sizeof(float));
        }

        std::vector<float> re(fftSize, 0.0f);
        std::vector<float> im(fftSize, 0.0f);

        uint64_t w = ms->tapWriteIdx.load(std::memory_order_acquire);
        size_t startOff = (w >= fftSize) ? static_cast<size_t>(w - fftSize) : 0;
        bool noWindow = (length & BASS_DATA_FFT_NOWINDOW) != 0;
        bool removeDc = (length & BASS_DATA_FFT_REMOVEDC) != 0;

        float mean = 0.0f;
        const size_t padding = w < fftSize ? fftSize - static_cast<size_t>(w) : 0;
        for (size_t i = padding; i < fftSize; ++i) {
            size_t idx = (startOff + i - padding) & TAP_MASK;
            float mono = 0.5f * (ms->tapL[idx].load(std::memory_order_relaxed) + ms->tapR[idx].load(std::memory_order_relaxed));
            re[i] = mono;
            mean += mono;
        }
        if (removeDc) {
            mean /= static_cast<float>(fftSize);
            for (size_t i = 0; i < fftSize; ++i) re[i] -= mean;
        }
        if (!noWindow) {
            double denom = static_cast<double>(fftSize - 1);
            for (size_t i = 0; i < fftSize; ++i) {
                float win = static_cast<float>(0.5 * (1.0 - std::cos(2.0 * kPi * static_cast<double>(i) / denom)));
                re[i] *= win;
            }
        }

        ComputeRadix2FFT(re.data(), im.data(), fftSize);

        // BASS FFT normalization
        float scale = (noWindow ? 1.0f : 2.0f) / static_cast<float>(fftSize);
        for (size_t i = 0; i < numBins; ++i) {
            out[i] = std::sqrt(re[i] * re[i] + im[i] * im[i]) * scale;
        }
        return static_cast<DWORD>(numBins * sizeof(float));
    }

    // A seek resets the write index, not the tap storage. Only read this generation.
    RenderAccess access(ms->renderGate);
    if (!access.acquired || ms->handle.load() != h) return 0;
    const size_t channels = ms->origChans;
    if (channels > 2) return static_cast<DWORD>(-1); // Only the routed pair is retained.
    const bool wantFloat = (length & BASS_DATA_FLOAT) || (ms->sampleFlags & BASS_SAMPLE_FLOAT);
    const bool want8Bit = (ms->sampleFlags & BASS_SAMPLE_8BITS) != 0;
    const size_t frameSize = channels * (wantFloat ? sizeof(float) : (want8Bit ? 1 : sizeof(int16_t)));
    const uint64_t w = ms->tapWriteIdx.load(std::memory_order_acquire);
    const size_t available = static_cast<size_t>(std::min<uint64_t>(w, TAP_FRAMES));
    const size_t frames = std::min<size_t>(available, (length & 0x0FFFFFFFu) / frameSize);
    for (size_t i = 0; i < frames; ++i) {
        size_t idx = static_cast<size_t>(w - frames + i) & TAP_MASK;
        for (size_t c = 0; c < channels; ++c) {
            float value = (c ? ms->tapR : ms->tapL)[idx].load(std::memory_order_relaxed);
            size_t offset = i * channels + c;
            if (wantFloat) {
                static_cast<float*>(buffer)[offset] = value;
            } else {
                value = std::max(-1.0f, std::min(1.0f, value));
                if (want8Bit) static_cast<uint8_t*>(buffer)[offset] = static_cast<uint8_t>(std::min(255.0f, 128 + value * 128));
                else static_cast<int16_t*>(buffer)[offset] = static_cast<int16_t>(std::min(32767.0f, value * 32768));
            }
        }
    }
    return static_cast<DWORD>(frames * frameSize);
}

// ============================================================================
// Background Decoder Thread & Epoch-Based Asset Reclamation
// ============================================================================

DWORD WINAPI MixerEngine::DecoderThreadProc(LPVOID param) {
    static_cast<MixerEngine*>(param)->RunDecoderLoop();
    return 0;
}

void MixerEngine::ReclaimRetiredAssets() {
    uint64_t curEp = renderEpoch_.load(std::memory_order_acquire);
    EnterCriticalSection(&assetCs_);
    if (!retiredAssets_.empty()) {
        auto it = retiredAssets_.begin();
        while (it != retiredAssets_.end()) {
            // Reclaim only after >= 3 RT callbacks have elapsed since retirement
            if (curEp > it->retireEpoch + 3) {
                it = retiredAssets_.erase(it);
            } else {
                ++it;
            }
        }
    }
    LeaveCriticalSection(&assetCs_);
}

void MixerEngine::RunDecoderLoop() {
    // Boost decoder thread via Windows MMCSS "Pro Audio" if avrt.dll is available
    typedef HANDLE(WINAPI* PFN_AvSetMmThreadCharacteristicsW)(LPCWSTR, LPDWORD);
    typedef BOOL(WINAPI* PFN_AvRevertMmThreadCharacteristics)(HANDLE);
    HMODULE hAvrt = LoadLibraryW(L"avrt.dll");
    HANDLE mmcssHandle = nullptr;
    PFN_AvRevertMmThreadCharacteristics pAvRevert = nullptr;
    if (hAvrt) {
        auto pAvSet = reinterpret_cast<PFN_AvSetMmThreadCharacteristicsW>(
            reinterpret_cast<void*>(GetProcAddress(hAvrt, "AvSetMmThreadCharacteristicsW")));
        pAvRevert = reinterpret_cast<PFN_AvRevertMmThreadCharacteristics>(
            reinterpret_cast<void*>(GetProcAddress(hAvrt, "AvRevertMmThreadCharacteristics")));
        if (pAvSet) {
            DWORD taskIdx = 0;
            mmcssHandle = pAvSet(L"Pro Audio", &taskIdx);
        }
    }

    while (!stopThreads_.load(std::memory_order_acquire)) {
        decoderWakePending_.store(false, std::memory_order_release);
        bool didWork = false;

        for (size_t i = 0; i < MAX_MUSIC_STREAMS; ++i) {
            MusicStream& ms = streams_[i];
            if (!ms.inUse.load(std::memory_order_acquire)) continue;
            uint32_t st = ms.state.load(std::memory_order_acquire);
            if (st != BASS_ACTIVE_PLAYING || ms.eofReached.load(std::memory_order_relaxed)) continue;

            uint64_t w = ms.writeIdx.load(std::memory_order_relaxed);
            uint64_t r = ms.readIdx.load(std::memory_order_acquire);
            if (w - r < 2560) {
                if (TryEnterCriticalSection(&ms.decodeCs)) {
                    if (ms.inUse.load(std::memory_order_acquire) &&
                        ms.state.load(std::memory_order_acquire) == BASS_ACTIVE_PLAYING &&
                        !ms.eofReached.load(std::memory_order_relaxed)) {
                        if (PrefillStreamLocked(ms, 1024)) didWork = true;
                    }
                    LeaveCriticalSection(&ms.decodeCs);
                }
            }
        }

        ReclaimRetiredAssets();

        if (!didWork) {
            WaitForSingleObject(wakeDecoderEvent_, 2);
        }
    }

    if (mmcssHandle && pAvRevert) pAvRevert(mmcssHandle);
    if (hAvrt) FreeLibrary(hAvrt);
}

// ============================================================================
// Real-Time Audio Thread Mixing (100% Lock-Free, Zero Allocation, Zero CLR!)
// ============================================================================

void MixerEngine::MixSampleVoices(float* sfxL, float* sfxR, long frames, double sampleRate, int resamplerQuality, int32_t& outActiveCount) {
    outActiveCount = 0;
    const float gVol = settings_.bassGlobalVolume.load(std::memory_order_relaxed) *
                       settings_.bassGVolSample.load(std::memory_order_relaxed);
    const float dtFrame = static_cast<float>(1.0 / sampleRate);

    for (size_t i = 0; i < MAX_SAMPLE_VOICES; ++i) {
        SampleVoice& v = voices_[i];
        uint32_t st = v.state.load(std::memory_order_relaxed);
        if (st != BASS_ACTIVE_PLAYING && v.lastStateSeen != BASS_ACTIVE_PLAYING) {
            continue;
        }
        st = v.state.load(std::memory_order_acquire);
        const SampleAsset* asset = v.asset.load(std::memory_order_acquire);

        if (st != BASS_ACTIVE_PLAYING) {
            // Click-free 24-sample micro-fadeout on sudden pause/stop (e.g. slider end)
            if (v.lastStateSeen == BASS_ACTIVE_PLAYING && (std::fabs(v.lastOutL) > 1e-5f || std::fabs(v.lastOutR) > 1e-5f)) {
                long fadeLen = (frames < 24) ? frames : 24;
                for (long k = 0; k < fadeLen; ++k) {
                    float g = 1.0f - static_cast<float>(k + 1) / static_cast<float>(fadeLen);
                    sfxL[k] += v.lastOutL * g;
                    sfxR[k] += v.lastOutR * g;
                }
                v.lastOutL = 0.0f;
                v.lastOutR = 0.0f;
            }
            v.lastStateSeen = st;
            continue;
        }

        if (!asset || asset->isSilent || asset->numFrames == 0) {
            // Silent sample (<1024B beatmap override): complete cleanly after 1 callback unless looping
            if (!v.loop.load(std::memory_order_relaxed)) {
                uint32_t expected = BASS_ACTIVE_PLAYING;
                v.state.compare_exchange_strong(expected, BASS_ACTIVE_STOPPED, std::memory_order_acq_rel);
            }
            v.lastStateSeen = BASS_ACTIVE_STOPPED;
            continue;
        }

        // Check reset / seek requests
        uint32_t resetReq = v.resetPosFlag.exchange(0, std::memory_order_acq_rel);
        if (resetReq > 0) {
            v.posFrame = 0.0;
        }
        double pendingSeek = v.pendingSeekFrame.exchange(-1.0, std::memory_order_acq_rel);
        if (pendingSeek >= 0.0) {
            v.posFrame = pendingSeek;
        }

        // Handle volume slide if active
        float vol = v.volume.load(std::memory_order_relaxed);
        if (v.slidingVol.load(std::memory_order_acquire)) {
            float target = v.slideVolTarget.load(std::memory_order_relaxed);
            float step = v.slideVolStepPerSec.load(std::memory_order_relaxed) * (dtFrame * static_cast<float>(frames));
            float next = vol + step;
            if ((step >= 0.0f && next >= target) || (step <= 0.0f && next <= target)) {
                next = target;
                v.slidingVol.store(false, std::memory_order_release);
            }
            v.volume.store(next, std::memory_order_relaxed);
            vol = next;
        }

        float pan = v.pan.load(std::memory_order_relaxed);
        float targetL = 0.0f, targetR = 0.0f;
        ComputeBassPanGains(vol * gVol, pan, targetL, targetR);

        const bool noRamp = (v.noRamp.load(std::memory_order_relaxed) != 0);
        if (noRamp || (v.lastStateSeen != BASS_ACTIVE_PLAYING && v.posFrame < 1.0)) {
            v.curGainL = targetL;
            v.curGainR = targetR;
        }
        const float rampCoeff = noRamp ? 1.0f : (1.0f / 64.0f);

        const double voiceFreq = static_cast<double>(v.freq.load(std::memory_order_relaxed));
        const double step = voiceFreq / sampleRate;
        const bool isLoop = v.loop.load(std::memory_order_relaxed);
        const size_t nFrames = asset->numFrames;
        const double dFrames = static_cast<double>(nFrames);
        const float* srcL = asset->pcmL.data();
        const float* srcR = asset->pcmR.data();

        ++outActiveCount;
        bool finished = false;
        float outSampleL = 0.0f;
        float outSampleR = 0.0f;

        for (long f = 0; f < frames; ++f) {
            if (v.posFrame >= dFrames) {
                if (isLoop) {
                    while (v.posFrame >= dFrames) v.posFrame -= dFrames;
                    if (v.posFrame < 0.0) v.posFrame = 0.0;
                } else {
                    finished = true;
                    break;
                }
            }

            size_t iPos = static_cast<size_t>(v.posFrame);
            if (iPos >= nFrames) iPos = nFrames - 1;
            float frac = static_cast<float>(v.posFrame - static_cast<double>(iPos));
            size_t p = iPos + 2; // Offset past 2 pre-guard frames

            float sL, sR;
            if (resamplerQuality >= 1) {
                sL = CubicHermite(srcL[p - 1], srcL[p], srcL[p + 1], srcL[p + 2], frac);
                sR = CubicHermite(srcR[p - 1], srcR[p], srcR[p + 1], srcR[p + 2], frac);
            } else {
                sL = srcL[p] + (srcL[p + 1] - srcL[p]) * frac;
                sR = srcR[p] + (srcR[p + 1] - srcR[p]) * frac;
            }

            v.curGainL += (targetL - v.curGainL) * rampCoeff;
            v.curGainR += (targetR - v.curGainR) * rampCoeff;

            outSampleL = sL * v.curGainL;
            outSampleR = sR * v.curGainR;
            sfxL[f] += outSampleL;
            sfxR[f] += outSampleR;

            v.posFrame += step;
        }

        v.lastOutL = finished ? 0.0f : outSampleL;
        v.lastOutR = finished ? 0.0f : outSampleR;
        v.approxFramePos.store(static_cast<uint64_t>(std::max(0.0, v.posFrame)), std::memory_order_relaxed);

        if (finished) {
            uint32_t expected = BASS_ACTIVE_PLAYING;
            v.state.compare_exchange_strong(expected, BASS_ACTIVE_STOPPED, std::memory_order_acq_rel);
            v.lastStateSeen = BASS_ACTIVE_STOPPED;
        } else {
            v.lastStateSeen = BASS_ACTIVE_PLAYING;
        }
    }
}

void MixerEngine::MixMusicStreams(float* musL, float* musR, long frames, double sampleRate, int64_t qpcTimestamp, double latencySec, int resamplerQuality, int32_t& outActiveCount) {
    outActiveCount = 0;
    bool needDecoderWake = false;
    const float gVol = settings_.bassGlobalVolume.load(std::memory_order_relaxed) *
                       settings_.bassGVolStream.load(std::memory_order_relaxed);
    const float dtFrame = static_cast<float>(1.0 / sampleRate);

    for (size_t i = 0; i < MAX_MUSIC_STREAMS; ++i) {
        MusicStream& ms = streams_[i];
        if (!ms.inUse.load(std::memory_order_acquire)) continue;

        RenderAccess access(ms.renderGate);
        if (!access.acquired || !ms.inUse.load(std::memory_order_acquire)) continue;
        uint32_t st = ms.state.load(std::memory_order_acquire);
        if (st != BASS_ACTIVE_PLAYING) {
            // Smooth 24-sample fadeout on pause/stop
            if (ms.rtLastState == BASS_ACTIVE_PLAYING && (std::fabs(ms.lastOutL) > 1e-5f || std::fabs(ms.lastOutR) > 1e-5f)) {
                long fadeLen = (frames < 24) ? frames : 24;
                for (long k = 0; k < fadeLen; ++k) {
                    float g = 1.0f - static_cast<float>(k + 1) / static_cast<float>(fadeLen);
                    musL[k] += ms.lastOutL * g;
                    musR[k] += ms.lastOutR * g;
                }
                ms.lastOutL = 0.0f;
                ms.lastOutR = 0.0f;
            }
            ms.rtLastState = st;
            continue;
        }

        uint32_t sGen = ms.seekGen.load(std::memory_order_acquire);
        uint32_t aGen = ms.activeGen.load(std::memory_order_acquire);
        if (sGen != aGen) {
            // Seek/flush in progress on main thread — wait cleanly for next callback
            continue;
        }

        if (ms.rtLastGen != aGen) {
            ms.fracPos = 0.0;
            ms.rtLastGen = aGen;
        }

        uint64_t r = ms.readIdx.load(std::memory_order_relaxed);
        uint64_t w = ms.writeIdx.load(std::memory_order_acquire);
        uint64_t avail = (w > r) ? (w - r) : 0;

        // The decoder can publish a final block after we sampled writeIdx.
        auto atEnd = [&] {
            return r == w && ms.eofReached.load(std::memory_order_acquire) &&
                   ms.writeIdx.load(std::memory_order_acquire) == w;
        };
        auto finish = [&] {
            if (ms.lengthBytes) {
                ms.playbackBytePos.store(ms.reverseDir.load() < 0 ? 0 : ms.lengthBytes, std::memory_order_release);
            } else if (ms.clock.valid.load()) {
                ms.playbackBytePos.store(static_cast<QWORD>(ms.rtBlockEnd), std::memory_order_release);
            }
            ms.clock.valid.store(false, std::memory_order_release);
            ms.state.store(BASS_ACTIVE_STOPPED, std::memory_order_release);
            ms.rtLastState = BASS_ACTIVE_STOPPED;
        };
        if (avail == 0) {
            if (atEnd()) finish();
            else if (ms.clock.valid.load()) {
                // A starved decoder can still have PCM queued at the DAC.
                // Drain it at the last rate, without advancing beyond that PCM.
                const double rate = ms.clock.bytesPerSec.load();
                const double elapsed = (qpcTimestamp - ms.clock.qpcTimestamp.load()) * qpcInvFreq_;
                const double pos = ms.clock.bytePos.load() + elapsed * rate;
                const double drained = rate >= 0 ? std::min(pos, ms.rtBlockEnd) : std::max(pos, ms.rtBlockEnd);
                UpdateCursor(ms, ms.playbackBytePos.load(), drained, rate >= 0);
            }
            continue;
        }

        ++outActiveCount;

        // Publish exact playback clock snapshot at START of this ASIO buffer!
        const double curFreq = static_cast<double>(ms.freq.load(std::memory_order_relaxed));
        const double tempoR = static_cast<double>(ms.tempoRatio.load(std::memory_order_relaxed));
        const double dirSign = static_cast<double>(ms.reverseDir.load(std::memory_order_relaxed));
        const double bytesPerSec = ms.origBytesPerFrame * curFreq * tempoR * dirSign;

        uint64_t startRingBytes = ms.ringBytePos[static_cast<size_t>(r & RING_MASK)];
        double startExactBytes = static_cast<double>(startRingBytes) + ms.fracPos * ms.origBytesPerFrame * tempoR * dirSign;
        if (startExactBytes < 0.0) startExactBytes = 0.0;

        // Anchor latency to this buffer. Stop interpolation at the last
        // available source frame if disk/decoder stalls cause a short buffer.
        const double start = startExactBytes - latencySec * bytesPerSec;
        const double duration = std::min(frames / sampleRate,
                                         (static_cast<double>(avail) - ms.fracPos) / curFreq);
        const bool forward = bytesPerSec >= 0.0;
        const bool wrap = r && r < ms.loopBufferedUntil.load(std::memory_order_acquire) &&
                          (forward ? startRingBytes < ms.rtBlockStart : startRingBytes > ms.rtBlockStart);
        ms.rtBlockStart = startRingBytes;
        ms.rtBlockEnd = std::max(0.0, startExactBytes + duration * bytesPerSec);
        uint32_t seq = ms.clock.seq.load(std::memory_order_relaxed);
        ms.clock.seq.store(seq + 1, std::memory_order_release);
        if (wrap || (!forward && !r && !ms.playbackBytePos.load())) {
            // Only the renderer can cross a loop boundary. Reverse decoders
            // may start at the end without an explicit seek.
            ms.playbackBytePos.store(startRingBytes, std::memory_order_release);
        }
        UpdateCursor(ms, ms.playbackBytePos.load(), start, forward);
        ms.clock.bytePos = start;
        ms.clock.qpcTimestamp = qpcTimestamp;
        ms.clock.bytesPerSec = bytesPerSec;
        ms.clock.durationSec = duration;
        ms.clock.valid = true;
        ms.clock.seq.store(seq + 2, std::memory_order_release);

        // Volume slide
        float vol = ms.volume.load(std::memory_order_relaxed);
        if (ms.slidingVol.load(std::memory_order_acquire)) {
            float target = ms.slideVolTarget.load(std::memory_order_relaxed);
            float stepV = ms.slideVolStepPerSec.load(std::memory_order_relaxed) * (dtFrame * static_cast<float>(frames));
            float next = vol + stepV;
            if ((stepV >= 0.0f && next >= target) || (stepV <= 0.0f && next <= target)) {
                next = target;
                ms.slidingVol.store(false, std::memory_order_release);
            }
            ms.volume.store(next, std::memory_order_relaxed);
            vol = next;
        }

        float pan = ms.pan.load(std::memory_order_relaxed);
        float targetL = 0.0f, targetR = 0.0f;
        ComputeBassPanGains(vol * gVol, pan, targetL, targetR);

        const bool noRamp = (ms.noRamp.load(std::memory_order_relaxed) != 0);
        if (noRamp) {
            ms.curGainL = targetL;
            ms.curGainR = targetR;
        }
        const float rampCoeff = noRamp ? 1.0f : (1.0f / 64.0f);

        const double step = curFreq / sampleRate;
        const float* rL = ms.ringL.data();
        const float* rR = ms.ringR.data();
        uint64_t tapW = ms.tapWriteIdx.load(std::memory_order_relaxed);
        ms.tapSampleRate.store(sampleRate, std::memory_order_relaxed);

        float outL = 0.0f, outR = 0.0f;
        for (long f = 0; f < frames && r < w; ++f) {
            float frac = static_cast<float>(ms.fracPos);
            uint64_t rem = w - r;
            float sL, sR;
            if (resamplerQuality >= 1 && rem >= 3 && r >= 1) {
                float lm1 = rL[static_cast<size_t>((r - 1) & RING_MASK)];
                float l0  = rL[static_cast<size_t>((r)     & RING_MASK)];
                float l1  = rL[static_cast<size_t>((r + 1) & RING_MASK)];
                float l2  = rL[static_cast<size_t>((r + 2) & RING_MASK)];
                float rm1 = rR[static_cast<size_t>((r - 1) & RING_MASK)];
                float r0  = rR[static_cast<size_t>((r)     & RING_MASK)];
                float r1  = rR[static_cast<size_t>((r + 1) & RING_MASK)];
                float r2  = rR[static_cast<size_t>((r + 2) & RING_MASK)];
                sL = CubicHermite(lm1, l0, l1, l2, frac);
                sR = CubicHermite(rm1, r0, r1, r2, frac);
            } else if (rem >= 2) {
                float l0 = rL[static_cast<size_t>((r)     & RING_MASK)];
                float l1 = rL[static_cast<size_t>((r + 1) & RING_MASK)];
                float r0 = rR[static_cast<size_t>((r)     & RING_MASK)];
                float r1 = rR[static_cast<size_t>((r + 1) & RING_MASK)];
                sL = l0 + (l1 - l0) * frac;
                sR = r0 + (r1 - r0) * frac;
            } else {
                sL = rL[static_cast<size_t>(r & RING_MASK)];
                sR = rR[static_cast<size_t>(r & RING_MASK)];
            }

            // Record unattenuated stream PCM into non-destructive tap for GetLevel & FFT2048!
            size_t tIdx = static_cast<size_t>(tapW & TAP_MASK);
            ms.tapL[tIdx].store(sL, std::memory_order_relaxed);
            ms.tapR[tIdx].store(sR, std::memory_order_relaxed);
            ++tapW;

            ms.curGainL += (targetL - ms.curGainL) * rampCoeff;
            ms.curGainR += (targetR - ms.curGainR) * rampCoeff;

            outL = sL * ms.curGainL;
            outR = sR * ms.curGainR;
            musL[f] += outL;
            musR[f] += outR;

            ms.fracPos += step;
            // Commit consumed whole frames immediately, even at a buffer boundary.
            const uint64_t advance = static_cast<uint64_t>(ms.fracPos);
            r += std::min(advance, w - r);
            ms.fracPos -= static_cast<double>(advance);
        }

        const bool hitEnd = atEnd();
        ms.readIdx.store(r, std::memory_order_release);
        ms.tapWriteIdx.store(tapW, std::memory_order_release);
        ms.lastOutL = hitEnd ? 0.0f : outL;
        ms.lastOutR = hitEnd ? 0.0f : outR;

        if (hitEnd) {
            finish();
        } else {
            ms.rtLastState = BASS_ACTIVE_PLAYING;
            if (!ms.eofReached.load(std::memory_order_relaxed) && (w - r) < 2048) {
                needDecoderWake = true;
            }
        }
    }

    // Only signal kernel event when ring buffer actually crosses below refill watermark (avoids 12k/s syscalls at 8-16 sample buffers!)
    if (needDecoderWake && wakeDecoderEvent_ && !decoderWakePending_.exchange(true, std::memory_order_acq_rel)) {
        SetEvent(wakeDecoderEvent_);
    }
}

void MixerEngine::Render(float* outL, float* outR, long frames, double sampleRate, int64_t qpcTimestamp, long outputLatencySamples) {
    if (frames <= 0) return;
    if (static_cast<size_t>(frames) > scratchMusL_.size()) {
        // Guard against unexpectedly huge driver buffer (>8192)
        frames = static_cast<long>(scratchMusL_.size());
    }

    double latencySec = settings_.latencyCompensationMs.load(std::memory_order_relaxed) * 0.001;
    if (settings_.autoCompensateLatency.load(std::memory_order_relaxed) && outputLatencySamples > 0) {
        latencySec += static_cast<double>(outputLatencySamples) / sampleRate;
    }

    memset(scratchMusL_.data(), 0, static_cast<size_t>(frames) * sizeof(float));
    memset(scratchMusR_.data(), 0, static_cast<size_t>(frames) * sizeof(float));
    memset(scratchSfxL_.data(), 0, static_cast<size_t>(frames) * sizeof(float));
    memset(scratchSfxR_.data(), 0, static_cast<size_t>(frames) * sizeof(float));

    const int resamplerQuality = settings_.resamplerQuality.load(std::memory_order_relaxed);
    int32_t activeVoices = 0;
    int32_t activeStreams = 0;

    {
        RenderAccess device(playbackGate_);
        if (device.acquired && !IsGlobalPaused()) {
            MixMusicStreams(scratchMusL_.data(), scratchMusR_.data(), frames, sampleRate, qpcTimestamp, latencySec, resamplerQuality, activeStreams);
            MixSampleVoices(scratchSfxL_.data(), scratchSfxR_.data(), frames, sampleRate, resamplerQuality, activeVoices);
        }
    }

    // UI Test Chime (gentle harmonic chord)
    uint32_t trig = testToneTrigger_.load(std::memory_order_acquire);
    if (trig != testToneSeen_) {
        testToneSeen_ = trig;
        testToneTime_ = 0.0;
        testTonePhase_ = 0.0;
    }
    if (testToneTime_ < 0.38) {
        double dt = 1.0 / sampleRate;
        for (long f = 0; f < frames; ++f) {
            if (testToneTime_ >= 0.38) break;
            double env = (testToneTime_ < 0.008)
                ? (testToneTime_ / 0.008)
                : std::exp(-(testToneTime_ - 0.008) * 11.0);
            double s = (0.55 * std::sin(2.0 * kPi * 523.25 * testToneTime_) +
                        0.30 * std::sin(2.0 * kPi * 659.25 * testToneTime_) +
                        0.20 * std::sin(2.0 * kPi * 783.99 * testToneTime_)) * env * 0.28;
            scratchSfxL_[f] += static_cast<float>(s);
            scratchSfxR_[f] += static_cast<float>(s);
            testToneTime_ += dt;
        }
    }

    const float masterVol = settings_.masterVolume.load(std::memory_order_relaxed);
    const float musTrim = settings_.musicVolumeTrim.load(std::memory_order_relaxed);
    const float sfxTrim = settings_.hitsoundVolumeTrim.load(std::memory_order_relaxed);
    const bool useLimiter = settings_.enableSoftLimiter.load(std::memory_order_relaxed);

    float pL = 0.0f, pR = 0.0f;
    float mpL = 0.0f, mpR = 0.0f;
    float spL = 0.0f, spR = 0.0f;

    for (long f = 0; f < frames; ++f) {
        float mL = scratchMusL_[f] * musTrim;
        float mR = scratchMusR_[f] * musTrim;
        float sL = scratchSfxL_[f] * sfxTrim;
        float sR = scratchSfxR_[f] * sfxTrim;

        float sumL = (mL + sL) * masterVol;
        float sumR = (mR + sR) * masterVol;

        if (useLimiter) {
            sumL = SoftLimit(sumL);
            sumR = SoftLimit(sumR);
        } else {
            if (sumL > 1.0f) sumL = 1.0f; else if (sumL < -1.0f) sumL = -1.0f;
            if (sumR > 1.0f) sumR = 1.0f; else if (sumR < -1.0f) sumR = -1.0f;
        }

        outL[f] = sumL;
        outR[f] = sumR;

        float amL = std::fabs(mL), amR = std::fabs(mR);
        float asL = std::fabs(sL), asR = std::fabs(sR);
        float aoL = std::fabs(sumL), aoR = std::fabs(sumR);
        if (amL > mpL) mpL = amL;
        if (amR > mpR) mpR = amR;
        if (asL > spL) spL = asL;
        if (asR > spR) spR = asR;
        if (aoL > pL) pL = aoL;
        if (aoR > pR) pR = aoR;
    }

    // Smooth peak hold decay for UI telemetry
    auto updatePeak = [](std::atomic<float>& dst, float cur) {
        float prev = dst.load(std::memory_order_relaxed);
        float next = (cur > prev) ? cur : (prev * 0.88f);
        if (next < 1e-4f) next = 0.0f;
        dst.store(next, std::memory_order_relaxed);
    };
    updatePeak(peakL_, pL);
    updatePeak(peakR_, pR);
    updatePeak(musicPeakL_, mpL);
    updatePeak(musicPeakR_, mpR);
    updatePeak(sfxPeakL_, spL);
    updatePeak(sfxPeakR_, spR);

    activeVoicesCount_.store(activeVoices, std::memory_order_relaxed);
    activeStreamsCount_.store(activeStreams, std::memory_order_relaxed);
    renderEpoch_.fetch_add(1, std::memory_order_release);
}

MixerTelemetry MixerEngine::GetTelemetry() {
    MixerTelemetry t{};
    t.peakL = peakL_.load(std::memory_order_relaxed);
    t.peakR = peakR_.load(std::memory_order_relaxed);
    t.musicPeakL = musicPeakL_.load(std::memory_order_relaxed);
    t.musicPeakR = musicPeakR_.load(std::memory_order_relaxed);
    t.sfxPeakL = sfxPeakL_.load(std::memory_order_relaxed);
    t.sfxPeakR = sfxPeakR_.load(std::memory_order_relaxed);
    t.activeSampleVoices = activeVoicesCount_.load(std::memory_order_relaxed);
    t.activeMusicStreams = activeStreamsCount_.load(std::memory_order_relaxed);

    EnterCriticalSection(&assetCs_);
    t.loadedSampleCount = static_cast<int32_t>(assets_.size());
    LeaveCriticalSection(&assetCs_);

    // Find primary playing or most recent music stream for position readout
    for (size_t i = 0; i < MAX_MUSIC_STREAMS; ++i) {
        MusicStream& ms = streams_[i];
        if (!ms.inUse.load(std::memory_order_acquire)) continue;
        uint32_t st = ms.state.load(std::memory_order_acquire);
        if (st == BASS_ACTIVE_PLAYING || t.musicLengthMs == 0.0) {
            HSTREAM h = ms.handle.load(std::memory_order_relaxed);
            QWORD posB = StreamGetPosition(h, BASS_POS_BYTE);
            double bps = ms.origBytesPerFrame * static_cast<double>(ms.origFreq);
            t.musicPlaying = (StreamIsActive(h) == BASS_ACTIVE_PLAYING) ? 1 : 0;
            t.musicPositionMs = (bps > 0.0 && posB != static_cast<QWORD>(-1)) ? (static_cast<double>(posB) / bps * 1000.0) : 0.0;
            t.musicLengthMs = (bps > 0.0) ? (static_cast<double>(ms.lengthBytes) / bps * 1000.0) : 0.0;
            t.musicRateRatio = ms.tempoRatio.load(std::memory_order_relaxed);
            t.musicEffectiveFreq = ms.freq.load(std::memory_order_relaxed);
            if (st == BASS_ACTIVE_PLAYING) break;
        }
    }

    return t;
}

} // namespace osuasio
