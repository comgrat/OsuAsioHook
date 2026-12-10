using System;
using System.IO.MemoryMappedFiles;
using System.Runtime.InteropServices;
using System.Threading;
using OsuAsioControl;

namespace OsuAsioSelfTest
{
    partial class Program
    {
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

        static unsafe void CheckIpcAndCleanup()
        {
            string name = @"Local\OsuAsioTest_" + Guid.NewGuid().ToString("N");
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
