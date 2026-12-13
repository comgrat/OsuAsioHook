using System;
using System.IO;
using System.IO.MemoryMappedFiles;
using System.Runtime.InteropServices;
using System.Threading;
using OsuAsioControl;

namespace OsuAsioSelfTest
{
    partial class Program
    {
        [DllImport("bass.dll", CallingConvention = CallingConvention.StdCall)]
        static extern bool BASS_Pause();
        [DllImport("bass.dll", CallingConvention = CallingConvention.StdCall)]
        static extern bool BASS_Start();
        [DllImport("bass.dll", CallingConvention = CallingConvention.StdCall)]
        static extern bool BASS_Stop();
        [DllImport("bass.dll", CallingConvention = CallingConvention.StdCall)]
        static extern uint BASS_StreamPutData(uint handle, short[] buffer, uint length);

        // A single bad sample between two good ones is invisible to a sleep-and-poll test.
        static void CheckContinuousClock(uint music, int milliseconds)
        {
            var timer = System.Diagnostics.Stopwatch.StartNew();
            ulong previous = 0, worst = 0;
            int errors = 0;
            do
            {
                for (int i = 0; i < 256; ++i)
                {
                    ulong pos = BASS_ChannelGetPosition(music, 0);
                    if (pos == ulong.MaxValue) { ++errors; continue; }
                    if (pos < previous) worst = Math.Max(worst, previous - pos);
                    previous = pos;
                }
            } while (timer.ElapsedMilliseconds < milliseconds);
            Assert(worst == 0 && errors == 0 && previous > 0,
                "Continuous forward playback never reports an earlier position",
                string.Format("max regression={0} bytes, errors={1}", worst, errors));
        }

        static void CheckDevicePlayback(uint music, uint sample)
        {
            uint voice = BASS_SampleGetChannel(sample, false);
            BASS_ChannelSetAttribute(voice, 2, 0.0f);
            Assert(!BASS_ChannelSetAttribute(voice, 1, float.NaN) && BASS_ErrorGetCode() == 20 &&
                !BASS_ChannelSetAttribute(music, 2, float.PositiveInfinity) && BASS_ErrorGetCode() == 20,
                "Non-finite attributes report BASS_ERROR_ILLPARAM on samples and music");
            BASS_ChannelPlay(voice, true);
            // Reserve enough space even if a previous build treats the reserved FFT code as valid.
            float[] guard = new float[32768];
            guard[0] = -1;
            uint result = BASS_ChannelGetData(voice, guard, 0x80000008u);
            Assert(result == uint.MaxValue && BASS_ErrorGetCode() == 20 && guard[0] == -1,
                "Invalid sample FFT size is rejected before writing");
            result = BASS_ChannelGetData(music, guard, 0x80000008u);
            Assert(result == uint.MaxValue && BASS_ErrorGetCode() == 20 && guard[0] == -1,
                "Invalid stream FFT size is rejected before writing");
            BASS_ChannelPlay(music, false);
            Thread.Sleep(100);
            double before = BASS_ChannelBytes2Seconds(music, BASS_ChannelGetPosition(music, 0));
            Assert(BASS_Pause() && BASS_ChannelIsActive(music) == 4 && BASS_ChannelIsActive(voice) == 4,
                "Device pause reports PAUSED_DEVICE on playing music and samples");
            ulong frozen = BASS_ChannelGetPosition(music, 0);
            Thread.Sleep(100);
            double paused = BASS_ChannelBytes2Seconds(music, frozen);
            Assert(frozen == BASS_ChannelGetPosition(music, 0) && Math.Abs(paused - before) < 0.03,
                "Device pause freezes the current position");
            bool started = BASS_Start();
            double resumed = BASS_ChannelBytes2Seconds(music, BASS_ChannelGetPosition(music, 0));
            Assert(started && BASS_ChannelIsActive(music) == 1 && BASS_ChannelIsActive(voice) == 1 &&
                Math.Abs(resumed - paused) < 0.03, "Device resume does not count paused time");
            BASS_Pause();
            bool stopped = BASS_Stop();
            started = BASS_Start();
            Assert(stopped && started && BASS_ChannelIsActive(music) == 0 && BASS_ChannelIsActive(voice) == 0,
                "Device stop prevents paused channels from resuming on start");
        }

        static void CheckPushStream()
        {
            uint stream = BASS_StreamCreate(44100, 1, 0, new IntPtr(-1), IntPtr.Zero);
            Assert(stream != 0 && BASS_ChannelSetAttribute(stream, 2, 0) && BASS_ChannelPlay(stream, false),
                "Start a muted mono push stream with no input");
            Thread.Sleep(40);
            Assert(BASS_ChannelIsActive(stream) == 2, "Empty BASS push stream reports STALLED");

            short[] samples = new short[8820];
            for (int i = 0; i < samples.Length; ++i) samples[i] = 1024;
            uint queued = BASS_StreamPutData(stream, samples, (uint)samples.Length * 2);
            for (int i = 0; i < 100 && BASS_ChannelGetLevel(stream) == 0; ++i) Thread.Sleep(5);
            float[] mono = { -1, -1 };
            uint bytes = BASS_ChannelGetData(stream, mono, 0x40000004u);
            Assert(queued != uint.MaxValue && BASS_ChannelIsActive(stream) == 1 &&
                bytes == 4 && Math.Abs(mono[0] - 0.03125f) < 0.001f && mono[1] == -1,
                "Push data resumes playback and exposes one complete mono float frame");
            for (int i = 0; i < 100 && BASS_ChannelIsActive(stream) == 1; ++i) Thread.Sleep(5);
            Thread.Sleep(20);
            ulong pos = BASS_ChannelGetPosition(stream, 0);
            Thread.Sleep(80);
            Assert(BASS_ChannelIsActive(stream) == 2 && pos == BASS_ChannelGetPosition(stream, 0),
                "Position freezes when the push stream runs out of input");
            BASS_StreamFree(stream);
        }

        [DllImport("bass.dll", CallingConvention = CallingConvention.StdCall)]
        static extern bool BASS_ChannelGetLevelEx(uint h, [In, Out] float[] levels, float seconds, uint flags);

        [DllImport("bass.dll", CallingConvention = CallingConvention.StdCall)]
        static extern uint BASS_StreamCreate(uint freq, uint channels, uint flags, IntPtr proc, IntPtr user);

        static void CheckPlaybackBoundaries(uint tempo)
        {
            bool seeksOk = true;
            for (int i = 0; i < 80; ++i)
            {
                double target = (i % 2 == 0) ? 1.25 : 0.5;
                seeksOk &= BASS_ChannelSetPosition(tempo, BASS_ChannelSeconds2Bytes(tempo, target), 0);
                Thread.Sleep(1);
            }
            Thread.Sleep(140);
            double position = BASS_ChannelBytes2Seconds(tempo, BASS_ChannelGetPosition(tempo, 0));
            Assert(seeksOk && position > 0.55 && position < 1.15 && BASS_ChannelGetLevel(tempo) != 0,
                "Repeated seeks resume audible playback at the last target", position.ToString("F3"));

            float[] peak = { 0, -123 };
            float[] rms = { 0, -123 };
            bool read = BASS_ChannelGetLevelEx(tempo, peak, 0.05f, 1)
                && BASS_ChannelGetLevelEx(tempo, rms, 0.05f, 1 | 4);
            Assert(read && peak[1] == -123 && rms[1] == -123, "Mono level writes exactly one float");
            Assert(peak[0] > 0 && rms[0] > 0.62f * peak[0] && rms[0] < 0.80f * peak[0],
                "Mono RMS of sine differs from peak");
            // Fill a complete 32768-point analysis window after the seek.
            Thread.Sleep(800);
            for (int code = 5; code <= 7; ++code)
            {
                int bins = (256 << code) / 2;
                float[] spectrum = new float[bins + 1];
                for (int i = 0; i < spectrum.Length; ++i) spectrum[i] = -1;
                uint bytes = BASS_ChannelGetData(tempo, spectrum, 0x80000000u | (uint)code);
                Assert(bytes == bins * 4 && spectrum[bins - 1] >= 0 && spectrum[bins] == -1 &&
                    Array.Exists(spectrum, v => v > 0.001f), "Full FFT" + (2 * bins) + " spectrum");
            }
            BASS_ChannelPause(tempo);
            peak[0] = -1;
            Assert(BASS_ChannelGetLevelEx(tempo, peak, 0.05f, 1) && peak[0] == 0 && peak[1] == -123,
                "Paused mono level preserves adjacent value");
        }

        static void CheckStreamCapacity()
        {
            uint[] handles = new uint[16];
            for (int i = 0; i < handles.Length; ++i)
                handles[i] = BASS_StreamCreate(44100, 2, 0, new IntPtr(-1), IntPtr.Zero);
            uint overflow = BASS_StreamCreate(44100, 2, 0, new IntPtr(-1), IntPtr.Zero);
            int err = BASS_ErrorGetCode();
            Assert(Array.TrueForAll(handles, h => h != 0) && overflow == 0 && err == 18,
                "17th playback stream rejected with BASS_ERROR_NOCHAN", "err=" + err);
            if (overflow != 0) BASS_StreamFree(overflow);
            BASS_StreamFree(handles[0]);
            handles[0] = BASS_StreamCreate(44100, 2, 0, new IntPtr(-1), IntPtr.Zero);
            Assert(handles[0] != 0, "Released playback slot can be reused");
            foreach (uint handle in handles) if (handle != 0) BASS_StreamFree(handle);
        }

        static void CheckPanelSettings(string name)
        {
            string path = Path.GetTempFileName();
            try
            {
                File.WriteAllText(path, "[ASIO]\r\nBufferSize=128\r\n[Audio]\r\n" +
                    "MasterVolume=0\r\nMusicVolumeTrim=0.5\r\nHitsoundVolumeTrim=1.5\r\n" +
                    "LatencyCompensationMs=-2.5\r\nAutoCompensateLatency=0\r\nEnableSoftLimiter=0\r\nResamplerQuality=0\r\n");
                using (var client = new SharedIpcClient(path, name, name + "_event"))
                {
                    var cfg = client.LoadIni("");
                    Assert(!cfg.DarkMode, "Old settings default to light mode");
                    client.PushConfig(cfg);
                    var state = client.ReadState();
                    Assert(state.masterVolume == 1f && state.musicVolumeTrim == 1f &&
                        state.hitsoundVolumeTrim == 1f && state.latencyCompensationMs == 0f,
                        "Legacy panel gains and offset leave in-game settings unchanged");

                    client.SaveDarkMode(true);
                    var dark = client.LoadIni("");
                    var unchanged = File.ReadAllLines(path);
                    Assert(dark.DarkMode && Array.IndexOf(unchanged, "MasterVolume=0") >= 0 &&
                        Array.IndexOf(unchanged, "LatencyCompensationMs=-2.5") >= 0,
                        "Saving dark mode alone preserves existing audio settings");
                    client.SaveDarkMode(false);
                    var afterTheme = client.ReadState();
                    Assert(!client.LoadIni("").DarkMode && afterTheme.configSeq == state.configSeq &&
                        afterTheme.commandFlags == 0, "Restoring light mode leaves the audio engine alone");

                    cfg.DarkMode = true;
                    client.SaveIni(cfg);
                    var saved = File.ReadAllLines(path);
                    Assert(Array.IndexOf(saved, "MasterVolume=1.000") >= 0 &&
                        Array.IndexOf(saved, "MusicVolumeTrim=1.000") >= 0 &&
                        Array.IndexOf(saved, "HitsoundVolumeTrim=1.000") >= 0 &&
                        Array.IndexOf(saved, "LatencyCompensationMs=0.00") >= 0,
                        "INI stores unity gain and zero offset for native readers");
                    var restored = client.LoadIni("");
                    Assert(restored.DarkMode && restored.BufferSize == 128 && !restored.AutoCompensateLatency &&
                        !restored.EnableSoftLimiter && restored.ResamplerQuality == 0,
                        "Full save preserves theme, ASIO and processing preferences");
                }
            }
            finally { File.Delete(path); }
        }

        static unsafe void CheckIpcAndCleanup()
        {
            string name = @"Local\OsuAsioTest_" + Guid.NewGuid().ToString("N");
            CheckPanelSettings(name + "_ini");
            using (var client = new SharedIpcClient("", name, name + "_event"))
            using (var map = MemoryMappedFile.OpenExisting(name))
            using (var view = map.CreateViewAccessor())
            {
                var cfg = new UserConfig { MasterVolume = 0.75f };
                const int iterations = 5000;
                Thread consumer = new Thread(delegate()
                {
                    byte* ptr = null;
                    view.SafeMemoryMappedViewHandle.AcquirePointer(ref ptr);
                    try
                    {
                        var state = (OsuAsioSharedState*)(ptr + view.PointerOffset);
                        for (int i = 0; i < iterations; i++)
                        {
                            Interlocked.Increment(ref *(int*)&state->telemetrySeq);
                            Interlocked.Exchange(ref *(int*)&state->commandFlags, 0);
                        }
                    }
                    finally { view.SafeMemoryMappedViewHandle.ReleasePointer(); }
                });
                consumer.Start();
                for (int i = 0; i < iterations; i++) client.PushConfig(cfg);
                consumer.Join();
                client.SendCommand(1);
                client.SendCommand(4);
                var final = client.ReadState();
                Assert(final.telemetrySeq == iterations && final.configSeq == iterations &&
                    final.masterVolume == 0.75f && final.commandFlags == 5, "Concurrent telemetry and UI mailbox ownership");
                view.Write(12, 0u);
                client.PushConfig(cfg);
                Assert(client.ReadState().commandFlags == 0, "Publishing config preserves consumed command bits");
            }
            Assert(OsuInjector.WorkerFinished(0) && !OsuInjector.WorkerFinished(258) &&
                !OsuInjector.WorkerFinished(uint.MaxValue), "Only a signalled worker permits buffer reclamation");
        }
    }
}
