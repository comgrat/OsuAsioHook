using System;
using System.IO;
using OsuAsioControl;
using System.Runtime.InteropServices;
using System.Text;
using System.Threading;

namespace OsuAsioSelfTest
{
    [StructLayout(LayoutKind.Sequential, Pack = 4)]
    struct BASS_DEVICEINFO { public IntPtr name; public IntPtr driver; public uint flags; }

    [StructLayout(LayoutKind.Sequential, Pack = 4)]
    struct BASS_INFO
    {
        public uint flags, hwsize, hwfree, freesam, free3d, minrate, maxrate;
        public int eax;
        public uint minbuf, dsver, latency, initflags, speakers, freq;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 4)]
    struct BASS_CHANNELINFO
    {
        public uint freq, chans, flags, ctype, origres, plugin, sample;
        public IntPtr filename;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 4)]
    struct BASS_SAMPLE
    {
        public uint freq;
        public float volume, pan;
        public uint flags, length, max, origres, chans, mingap, mode3d;
        public float mindist, maxdist;
        public uint iangle, oangle;
        public float outvol;
        public uint vam, priority;
    }

    [UnmanagedFunctionPointer(CallingConvention.StdCall)] delegate void FILECLOSEPROC(IntPtr user);
    [UnmanagedFunctionPointer(CallingConvention.StdCall)] delegate ulong FILELENPROC(IntPtr user);
    [UnmanagedFunctionPointer(CallingConvention.StdCall)] delegate uint FILEREADPROC(IntPtr buffer, uint length, IntPtr user);
    [UnmanagedFunctionPointer(CallingConvention.StdCall)] delegate bool FILESEEKPROC(ulong offset, IntPtr user);

    [StructLayout(LayoutKind.Sequential, Pack = 4)]
    struct BASS_FILEPROCS
    {
        public FILECLOSEPROC close;
        public FILELENPROC length;
        public FILEREADPROC read;
        public FILESEEKPROC seek;
    }

    partial class Program
    {
        [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
        static extern IntPtr LoadLibraryW(string path);

        [DllImport("OsuAsioHook.dll", CallingConvention = CallingConvention.StdCall)]
        static extern uint OsuAsio_GetHookedBassCount();
        [DllImport("OsuAsioHook.dll", CallingConvention = CallingConvention.StdCall)]
        static extern uint OsuAsio_GetHookedBassFxCount();
        [DllImport("OsuAsioHook.dll", CallingConvention = CallingConvention.StdCall)]
        static extern bool OsuAsio_IsAsioRunning();
        [DllImport("OsuAsioHook.dll", CallingConvention = CallingConvention.StdCall, CharSet = CharSet.Ansi)]
        static extern bool OsuAsio_QueryDriverCaps(
            string driverName, out double sr, out int minB, out int maxB, out int prefB, out int gran, out int ch, out int st,
            StringBuilder activeName, int activeLen, StringBuilder err, int errLen);

        [DllImport("bass.dll", CallingConvention = CallingConvention.StdCall)] static extern bool BASS_Init(int device, uint freq, uint flags, IntPtr win, IntPtr clsid);
        [DllImport("bass.dll", CallingConvention = CallingConvention.StdCall)] static extern bool BASS_Free();
        [DllImport("bass.dll", CallingConvention = CallingConvention.StdCall)] static extern uint BASS_GetDevice();
        [DllImport("bass.dll", CallingConvention = CallingConvention.StdCall)] static extern bool BASS_GetDeviceInfo(uint device, out BASS_DEVICEINFO info);
        [DllImport("bass.dll", CallingConvention = CallingConvention.StdCall)] static extern bool BASS_GetInfo(out BASS_INFO info);
        [DllImport("bass.dll", CallingConvention = CallingConvention.StdCall)] static extern bool BASS_SetConfig(uint opt, uint val);
        [DllImport("bass.dll", CallingConvention = CallingConvention.StdCall)] static extern int BASS_ErrorGetCode();

        [DllImport("bass.dll", CallingConvention = CallingConvention.StdCall)] static extern uint BASS_StreamCreateFileUser(uint system, uint flags, ref BASS_FILEPROCS procs, IntPtr user);
        [DllImport("bass.dll", CallingConvention = CallingConvention.StdCall)] static extern bool BASS_StreamFree(uint handle);
        [DllImport("bass.dll", CallingConvention = CallingConvention.StdCall)] static extern uint BASS_SampleCreate(uint len, uint freq, uint chans, uint max, uint flags);
        [DllImport("bass.dll", CallingConvention = CallingConvention.StdCall)] static extern uint BASS_SampleLoad(bool mem, byte[] file, ulong offset, uint len, uint max, uint flags);
        [DllImport("bass.dll", CallingConvention = CallingConvention.StdCall)] static extern bool BASS_SampleGetInfo(uint handle, out BASS_SAMPLE info);
        [DllImport("bass.dll", CallingConvention = CallingConvention.StdCall)] static extern bool BASS_SampleGetData(uint handle, short[] buf);
        [DllImport("bass.dll", CallingConvention = CallingConvention.StdCall)] static extern uint BASS_SampleGetChannel(uint handle, bool onlynew);
        [DllImport("bass.dll", CallingConvention = CallingConvention.StdCall)] static extern bool BASS_SampleStop(uint handle);
        [DllImport("bass.dll", CallingConvention = CallingConvention.StdCall)] static extern bool BASS_SampleFree(uint handle);

        [DllImport("bass.dll", CallingConvention = CallingConvention.StdCall)] static extern bool BASS_ChannelPlay(uint handle, bool restart);
        [DllImport("bass.dll", CallingConvention = CallingConvention.StdCall)] static extern bool BASS_ChannelPause(uint handle);
        [DllImport("bass.dll", CallingConvention = CallingConvention.StdCall)] static extern bool BASS_ChannelStop(uint handle);
        [DllImport("bass.dll", CallingConvention = CallingConvention.StdCall)] static extern uint BASS_ChannelIsActive(uint handle);
        [DllImport("bass.dll", CallingConvention = CallingConvention.StdCall)] static extern uint BASS_ChannelGetDevice(uint handle);
        [DllImport("bass.dll", CallingConvention = CallingConvention.StdCall)] static extern ulong BASS_ChannelGetPosition(uint handle, uint mode);
        [DllImport("bass.dll", CallingConvention = CallingConvention.StdCall)] static extern bool BASS_ChannelSetPosition(uint handle, ulong pos, uint mode);
        [DllImport("bass.dll", CallingConvention = CallingConvention.StdCall)] static extern ulong BASS_ChannelGetLength(uint handle, uint mode);
        [DllImport("bass.dll", CallingConvention = CallingConvention.StdCall)] static extern double BASS_ChannelBytes2Seconds(uint handle, ulong pos);
        [DllImport("bass.dll", CallingConvention = CallingConvention.StdCall)] static extern ulong BASS_ChannelSeconds2Bytes(uint handle, double pos);
        [DllImport("bass.dll", CallingConvention = CallingConvention.StdCall)] static extern bool BASS_ChannelSetAttribute(uint handle, uint attrib, float val);
        [DllImport("bass.dll", CallingConvention = CallingConvention.StdCall)] static extern bool BASS_ChannelGetAttribute(uint handle, uint attrib, out float val);
        [DllImport("bass.dll", CallingConvention = CallingConvention.StdCall)] static extern uint BASS_ChannelGetData(uint handle, float[] buf, uint len);
        [DllImport("bass.dll", CallingConvention = CallingConvention.StdCall)] static extern uint BASS_ChannelGetLevel(uint handle);
        [DllImport("bass.dll", CallingConvention = CallingConvention.StdCall)] static extern bool BASS_ChannelGetInfo(uint handle, out BASS_CHANNELINFO info);

        [DllImport("bass_fx.dll", CallingConvention = CallingConvention.StdCall)] static extern uint BASS_FX_TempoCreate(uint chan, uint flags);
        [DllImport("bass_fx.dll", CallingConvention = CallingConvention.StdCall)] static extern uint BASS_FX_ReverseCreate(uint chan, float decBlock, uint flags);

        static unsafe bool IsMockDriver(OsuAsioSharedState state)
        {
            return SharedIpcClient.ReadFixedString(state.activeDriverName, 128) == "Mock ASIO (Self-Test)";
        }

        static int failures = 0;

        static void Assert(bool cond, string name, string detail = "")
        {
            if (cond) Console.WriteLine("[PASS] " + name + (string.IsNullOrEmpty(detail) ? "" : " (" + detail + ")"));
            else { Console.WriteLine("[FAIL] " + name + (string.IsNullOrEmpty(detail) ? "" : " (" + detail + ")")); failures++; }
        }

        static byte[] MakeSineWav(double seconds, int freqHz, double toneHz, double amp = 0.08)
        {
            int samples = (int)(seconds * freqHz);
            int dataBytes = samples * 4;
            using (var ms = new MemoryStream())
            using (var bw = new BinaryWriter(ms))
            {
                bw.Write(Encoding.ASCII.GetBytes("RIFF"));
                bw.Write(36 + dataBytes);
                bw.Write(Encoding.ASCII.GetBytes("WAVEfmt "));
                bw.Write(16); bw.Write((short)1); bw.Write((short)2);
                bw.Write(freqHz); bw.Write(freqHz * 4); bw.Write((short)4); bw.Write((short)16);
                bw.Write(Encoding.ASCII.GetBytes("data")); bw.Write(dataBytes);
                for (int i = 0; i < samples; i++)
                {
                    short s = (short)(Math.Sin(2.0 * Math.PI * toneHz * i / freqHz) * amp * 32767.0);
                    bw.Write(s); bw.Write(s);
                }
                return ms.ToArray();
            }
        }

        static BASS_FILEPROCS MemoryFile(byte[] songWav)
        {
            long streamPos = 0;
            return new BASS_FILEPROCS
            {
                close = (u) => { },
                length = (u) => (ulong)songWav.Length,
                read = (buf, len, u) =>
                {
                    int avail = (int)Math.Min(len, songWav.Length - streamPos);
                    if (avail <= 0) return 0;
                    Marshal.Copy(songWav, (int)streamPos, buf, avail);
                    streamPos += avail;
                    return (uint)avail;
                },
                seek = (off, u) =>
                {
                    if (off > (ulong)songWav.Length) return false;
                    streamPos = (long)off;
                    return true;
                }
            };
        }

        static int Main(string[] args)
        {
            bool useMock = false;
            bool testHotAttach = false;
            bool split = false;
            int mockSr = 48000;
            int mockBuf = 128;
            string bassDir = null;
            foreach (var a in args)
            {
                if (a.StartsWith("--bass-dir=", StringComparison.OrdinalIgnoreCase)) bassDir = a.Substring(11);
                else if (a == "--hardware") continue;
                else if (a == "--split-hardware") split = true;
                else if (a == "--mock") useMock = true;
                else if (a == "--mock16") { useMock = true; mockSr = 192000; mockBuf = 16; }
                else if (a == "--mockmin") { useMock = true; mockSr = 48000; mockBuf = -1; }
                else if (a == "--hotattach") { testHotAttach = true; }
                else if (a == "--split" || a == "--split-hotattach")
                {
                    useMock = split = true;
                    testHotAttach = a == "--split-hotattach";
                }
            }
            string selfDir = Path.GetDirectoryName(typeof(Program).Assembly.Location);

            string[] candidates = bassDir == null ? new[] { selfDir, Path.Combine(selfDir, "..", ".."), Environment.CurrentDirectory } : new[] { bassDir };
            bassDir = Array.Find(candidates, dir => File.Exists(Path.Combine(dir, "bass.dll")) && File.Exists(Path.Combine(dir, "bass_fx.dll")));
            if (bassDir == null) { Console.Error.WriteLine("Missing bass.dll or bass_fx.dll. Supply --bass-dir=<osu! directory>."); return 2; }
            bassDir = Path.GetFullPath(bassDir);

            // Select the route before loading the DLL, including in the legacy hardware tests.
            // Never write the user's config.ini or the running game's IPC map.
            string suffix = "_" + System.Diagnostics.Process.GetCurrentProcess().Id;
            using (var client = new SharedIpcClient(Path.Combine(selfDir, "config.ini"),
                SharedIpcClient.ShmName + suffix, SharedIpcClient.EventName + suffix))
            {
                var cfg = useMock ? new UserConfig {
                    DriverName = "__MOCK_ASIO__", SampleRate = mockSr, BufferSize = mockBuf
                } : client.LoadIni("");
                cfg.NativeMusic = split;
                if (split && !useMock) cfg.SampleRate = 0; // Keep the current rate during the silent hardware test.
                client.PushConfig(cfg);
                if (split) return CheckSplitOutput(selfDir, bassDir, testHotAttach, useMock, client, cfg);
                return CheckAsioOutput(selfDir, bassDir, testHotAttach, useMock, client, cfg);
            }
        }

        static int CheckAsioOutput(string selfDir, string bassDir, bool testHotAttach, bool useMock,
            SharedIpcClient client, UserConfig cfg)
        {
            if (testHotAttach)
            {
                Console.WriteLine("=== OsuAsioHook Hot-Attach Auto-Migration Test ===");
                // Step 1: Initialize real BASS BEFORE OsuAsioHook.dll is loaded (simulating already-running osu!)
                if (LoadLibraryW(Path.Combine(bassDir, "bass.dll")) == IntPtr.Zero) return 2;
                bool preInit = BASS_Init(-1, 44100, 0x1000, IntPtr.Zero, IntPtr.Zero);
                uint preDev = BASS_GetDevice();
                Assert(preInit && preDev != uint.MaxValue && preDev != 0, "Pre-init real BASS on Windows default audio before inject", "preDev=" + preDev);

                // Step 2: Hot-inject OsuAsioHook.dll into already-initialized process
                IntPtr hPre = LoadLibraryW(Path.Combine(selfDir, "OsuAsioHook.dll"));
                Assert(hPre != IntPtr.Zero && OsuAsio_GetHookedBassCount() >= 40, "Hot-attach hooks bass.dll immediately", "hooks=" + OsuAsio_GetHookedBassCount());

                // Step 3: Simulate osu!.exe's built-in device poller checking BASS_GetDeviceInfo(BASS_GetDevice())
                uint pollDev = BASS_GetDevice();
                BASS_DEVICEINFO pollInfo;
                bool gotPoll = BASS_GetDeviceInfo(pollDev, out pollInfo);
                Assert(gotPoll && (pollInfo.flags & 1u) == 0 && (pollInfo.flags & 2u) == 0,
                    "Poller sees old WASAPI device disabled (flags=0 -> auto-triggers AudioEngine.Initialize!)",
                    string.Format("dev={0} flags=0x{1:X}", pollDev, pollInfo.flags));

                // Step 4: osu! executes Free -> Init(-1) -> transitions cleanly onto ASIO!
                Assert(BASS_Free(), "Hot-attach migration: BASS_Free() tears down old WASAPI");
                Assert(BASS_Init(-1, 44100, 0x1000, IntPtr.Zero, IntPtr.Zero), "Hot-attach migration: BASS_Init(-1) opens ASIO");
                Assert(OsuAsio_IsAsioRunning(), "Hot-attach migration: ASIO is now LIVE and streaming!");
                BASS_DEVICEINFO afterInfo;
                BASS_GetDeviceInfo(BASS_GetDevice(), out afterInfo);
                Assert((afterInfo.flags & 7u) == 7u, "Post-migration device stably reports ENABLED|DEFAULT|INIT", "flags=0x" + afterInfo.flags.ToString("X"));

                BASS_Free();
                Console.WriteLine(failures == 0 ? "\nHOT-ATTACH AUTO-MIGRATION TEST PASSED (0 FAILURES)!" : "\nFAILED: " + failures);
                return failures == 0 ? 0 : 1;
            }

            int mockSr = cfg.SampleRate, mockBuf = cfg.BufferSize;
            Console.WriteLine("=== OsuAsioHook Real-DLL Integration Test (" +
                (useMock ? (mockSr + "Hz / buf=" + mockBuf + " Mock Clock") : "Hardware ASIO") + ") ===");

            // 1. Load OsuAsioHook.dll BEFORE bass.dll (exact startup injection flow!)
            string hookDll = Path.Combine(selfDir, "OsuAsioHook.dll");
            IntPtr hHook = LoadLibraryW(hookDll);
            Assert(hHook != IntPtr.Zero, "Load OsuAsioHook.dll prior to BASS", "HMODULE=0x" + hHook.ToInt32().ToString("X"));

            // 2. Trigger CLR P/Invoke lazy loading of bass.dll & bass_fx.dll
            if (LoadLibraryW(Path.Combine(bassDir, "bass.dll")) == IntPtr.Zero) return 2;
            BASS_SetConfig(0, 100);
            BASS_SetConfig(68, 1); // BASS_CONFIG_MP3_OLDGAPS
            BASS_SetConfig(40, 1); // BASS_CONFIG_MF_DISABLE

            // Force load bass_fx.dll
            if (LoadLibraryW(Path.Combine(bassDir, "bass_fx.dll")) == IntPtr.Zero) return 2;

            uint hookedBass = OsuAsio_GetHookedBassCount();
            uint hookedFx = OsuAsio_GetHookedBassFxCount();
            Assert(hookedBass >= 40, "Auto-hooked bass.dll via LoadLibraryExW", "hooked=" + hookedBass);
            Assert(hookedFx == 2, "Auto-hooked bass_fx.dll via LoadLibraryExW", "hooked=" + hookedFx);

            // 3. Virtual device enumeration
            BASS_DEVICEINFO d0, d1;
            Assert(BASS_GetDeviceInfo(0, out d0), "BASS_GetDeviceInfo(0)", Marshal.PtrToStringAnsi(d0.name));
            Assert(BASS_GetDeviceInfo(1, out d1), "BASS_GetDeviceInfo(1)",
                string.Format("name='{0}' flags=0x{1:X}", Marshal.PtrToStringAnsi(d1.name), d1.flags));
            Assert((d1.flags & 3u) == 3u, "Device 1 has ENABLED|DEFAULT (prevents osu! poller re-init bug)");

            // 4. BASS_Init(-1, 44100, 0x1000, 0, 0) — exact osu!stable call!
            bool initOk = BASS_Init(-1, 44100, 0x1000, IntPtr.Zero, IntPtr.Zero);
            Assert(initOk, "BASS_Init(-1, 44100, 0x1000)", "err=" + BASS_ErrorGetCode());
            Assert(BASS_GetDevice() == 1, "BASS_GetDevice() == 1", "dev=" + BASS_GetDevice());
            BASS_GetDeviceInfo(1, out d1);
            Assert((d1.flags & 7u) == 7u, "Device 1 flags == ENABLED|DEFAULT|INIT", "flags=0x" + d1.flags.ToString("X"));

            BASS_INFO binfo;
            Assert(BASS_GetInfo(out binfo), "BASS_GetInfo()",
                string.Format("freq={0} lat={1}ms minbuf={2}ms flags=0x{3:X}", binfo.freq, binfo.latency, binfo.minbuf, binfo.flags));
            Assert((binfo.flags & 0x40000u) == 0, "BASS_GetInfo flags does NOT indicate DirectSound fallback");
            Assert(OsuAsio_IsAsioRunning(), "Native ASIO driver is live and streaming!");

            Assert(client.ReadState().activeNativeMusic == 0, "Full ASIO route selected");
            if (useMock)
            {
                var actual = client.ReadState();
                Assert(actual.asioRunning != 0 && actual.sampleRate == mockSr &&
                    actual.bufferSize == (mockBuf < 0 ? 8 : mockBuf) && IsMockDriver(actual),
                    "Requested mock backend, sample rate and buffer actually active");
            }

            // 5. Music stream via BASS_StreamCreateFileUser + BASS_FX_TempoCreate + BASS_FX_ReverseCreate
            byte[] songWav = MakeSineWav(4.0, 44100, 440.0, 0.04); // gentle -28dB test tone
            BASS_FILEPROCS procs = MemoryFile(songWav);

            uint dec = BASS_StreamCreateFileUser(0, 0x220000, ref procs, IntPtr.Zero);
            Assert(dec != 0, "BASS_StreamCreateFileUser(DECODE|PRESCAN)", "h=0x" + dec.ToString("X"));

            uint tempo = BASS_FX_TempoCreate(dec, 0);
            uint rev = BASS_FX_ReverseCreate(dec, 5.0f, 0);
            Assert(tempo != 0 && rev != 0, "BASS_FX_TempoCreate + ReverseCreate",
                string.Format("tempo=0x{0:X} rev=0x{1:X}", tempo, rev));

            BASS_CHANNELINFO cinfo;
            Assert(BASS_ChannelGetInfo(tempo, out cinfo) && (cinfo.flags & 0x200000u) == 0,
                "BASS_ChannelGetInfo masks internal DECODE flag", "flags=0x" + cinfo.flags.ToString("X"));

            // Set osu! tempo options & gentle volume
            BASS_ChannelSetAttribute(tempo, 0x10012, 1f);
            BASS_ChannelSetAttribute(tempo, 0x10015, 4f);
            BASS_ChannelSetAttribute(tempo, 0x10013, 30f);
            BASS_ChannelSetAttribute(tempo, 2, 0.15f); // volume

            Assert(BASS_ChannelPlay(tempo, false), "BASS_ChannelPlay(tempo)");
            Assert(BASS_ChannelIsActive(tempo) == 1, "Tempo stream active == PLAYING");

            if (useMock) CheckContinuousClock(tempo, 260);
            else Thread.Sleep(260);
            double t1 = BASS_ChannelBytes2Seconds(tempo, BASS_ChannelGetPosition(tempo, 0));
            Assert(t1 > 0.12 && t1 < 0.40, "1.0x QPC clock position advances accurately", string.Format("t1={0:0.000}s", t1));

            // Non-destructive FFT2048 & GetLevel stress test (100 calls in a row must NOT consume/fast-forward!)
            float[] fft = new float[1024];
            double tBeforeFft = BASS_ChannelBytes2Seconds(tempo, BASS_ChannelGetPosition(tempo, 0));
            for (int k = 0; k < 100; k++) BASS_ChannelGetData(tempo, fft, 0x80000003u);
            double tAfterFft = BASS_ChannelBytes2Seconds(tempo, BASS_ChannelGetPosition(tempo, 0));
            uint level = BASS_ChannelGetLevel(tempo);
            int maxBin = 0; float maxVal = 0f;
            for (int b = 1; b < 512; b++) { if (fft[b] > maxVal) { maxVal = fft[b]; maxBin = b; } }
            Assert((tAfterFft - tBeforeFft) < 0.05, "100x FFT2048 calls do NOT consume/fast-forward music stream!",
                string.Format("dt={0:0.000}s peakBin={1} peakVal={2:0.0000}", tAfterFft - tBeforeFft, maxBin, maxVal));
            Assert(level != 0 && maxVal > 0.001f, "GetLevel & FFT2048 return live non-zero spectrum",
                string.Format("level=0x{0:X8} (L={1}, R={2}) peakBin={3}", level, level & 0xFFFF, level >> 16, maxBin));

            // DoubleTime (+50% tempo)
            BASS_ChannelSetAttribute(tempo, 0x10000, 50.0f);
            double tDt0 = BASS_ChannelBytes2Seconds(tempo, BASS_ChannelGetPosition(tempo, 0));
            Thread.Sleep(250);
            double tDt1 = BASS_ChannelBytes2Seconds(tempo, BASS_ChannelGetPosition(tempo, 0));
            double dtDelta = tDt1 - tDt0;
            Assert(dtDelta > 0.28 && dtDelta < 0.50, "DoubleTime (+50% tempo) advances at ~1.5x speed",
                string.Format("delta={0:0.000}s over 0.25s", dtDelta));

            // Nightcore (tempo=0, freq=66150)
            BASS_ChannelSetAttribute(tempo, 0x10000, 0.0f);
            BASS_ChannelSetAttribute(tempo, 1, 66150.0f);
            double tNc0 = BASS_ChannelBytes2Seconds(tempo, BASS_ChannelGetPosition(tempo, 0));
            Thread.Sleep(250);
            double tNc1 = BASS_ChannelBytes2Seconds(tempo, BASS_ChannelGetPosition(tempo, 0));
            double ncDelta = tNc1 - tNc0;
            Assert(ncDelta > 0.28 && ncDelta < 0.50, "Nightcore (66150 Hz) advances at ~1.5x speed",
                string.Format("delta={0:0.000}s over 0.25s", ncDelta));

            // Fail slowdown (freq down to 101 Hz)
            BASS_ChannelSetAttribute(tempo, 1, 101.0f);
            float readFreq;
            BASS_ChannelGetAttribute(tempo, 1, out readFreq);
            Assert(Math.Abs(readFreq - 101.0f) < 0.5f, "Fail slowdown freq=101Hz accepted cleanly", "freq=" + readFreq);
            BASS_ChannelSetAttribute(tempo, 1, 44100.0f);

            // Pause & Resume anti-jump check
            Assert(BASS_ChannelPause(tempo), "BASS_ChannelPause(tempo)");
            Assert(BASS_ChannelIsActive(tempo) == 3, "State == PAUSED (3)");
            double tPaused0 = BASS_ChannelBytes2Seconds(tempo, BASS_ChannelGetPosition(tempo, 0));
            Thread.Sleep(150);
            double tPaused1 = BASS_ChannelBytes2Seconds(tempo, BASS_ChannelGetPosition(tempo, 0));
            Assert(Math.Abs(tPaused1 - tPaused0) < 0.002, "Paused position stays completely frozen",
                string.Format("{0:0.000}s -> {1:0.000}s", tPaused0, tPaused1));

            BASS_ChannelPlay(tempo, false);
            double tResumed = BASS_ChannelBytes2Seconds(tempo, BASS_ChannelGetPosition(tempo, 0));
            Assert(Math.Abs(tResumed - tPaused1) < 0.025, "Immediate resume has ZERO stale QPC jump",
                string.Format("paused={0:0.000}s resumed={1:0.000}s", tPaused1, tResumed));

            // Seek accuracy check
            ulong seekBytes = BASS_ChannelSeconds2Bytes(tempo, 2.0);
            Assert(BASS_ChannelSetPosition(tempo, seekBytes, 0), "BASS_ChannelSetPosition(2.0s)");
            double tSeeked = BASS_ChannelBytes2Seconds(tempo, BASS_ChannelGetPosition(tempo, 0));
            Assert(Math.Abs(tSeeked - 2.0) < 0.05, "Immediate GetPosition after seek == 2.0s",
                string.Format("tSeeked={0:0.000}s", tSeeked));

            // 6. Hitsound samples, silent <1024B sample, leading silence scan, spinner pitch, polyphony
            uint silentSmp = BASS_SampleCreate(0, 44100, 2, 8, 0x20000);
            Assert(silentSmp == 0, "Silent <1024B BASS_SampleCreate(0) returns 0 like vanilla BASS");

            byte[] hitWav = MakeSineWav(0.18, 44100, 880.0, 0.06);
            uint hs = BASS_SampleLoad(true, hitWav, 0, (uint)hitWav.Length, 8, 0x20000);
            Assert(hs != 0, "BASS_SampleLoad(mem=true, max=8, OVER_POS)", "hSample=0x" + hs.ToString("X"));

            BASS_SAMPLE sinfo;
            Assert(BASS_SampleGetInfo(hs, out sinfo) && sinfo.length > 8192, "BASS_SampleGetInfo passes real length",
                "len=" + sinfo.length + " freq=" + sinfo.freq);
            short[] pcmCheck = new short[sinfo.length / 2];
            Assert(BASS_SampleGetData(hs, pcmCheck) && Math.Abs(pcmCheck[20]) > 10,
                "BASS_SampleGetData returns real PCM for osu! leading-silence scanner");

            // 12-voice rapid polyphony burst on max=8 sample
            uint[] chs = new uint[12];
            for (int i = 0; i < 12; i++)
            {
                chs[i] = BASS_SampleGetChannel(hs, false);
                BASS_ChannelSetAttribute(chs[i], 11, 1.0f); // NORAMP
                BASS_ChannelSetAttribute(chs[i], 2, 0.25f); // VOL
                BASS_ChannelSetAttribute(chs[i], 3, (i % 2 == 0) ? -0.4f : 0.4f); // PAN
                BASS_ChannelSetAttribute(chs[i], 1, 44100.0f * (1.0f + i * 0.03f)); // FREQ
                BASS_ChannelPlay(chs[i], true);
            }
            Assert(chs[11] != 0 && BASS_ChannelIsActive(chs[11]) == 1, "Polyphony 12-hit burst + voice stealing works cleanly");

            // Looping spinner sample with dynamic 20k -> 100k Hz pitch & length > 8192 check
            uint spinSample = BASS_SampleLoad(true, hitWav, 0, (uint)hitWav.Length, 4, 0x20004); // OVER_POS | LOOP
            uint spinCh = BASS_SampleGetChannel(spinSample, false);
            ulong spinLen = BASS_ChannelGetLength(spinCh, 0);
            Assert(spinLen > 8192, "BASS_ChannelGetLength(sampleChannel) > 8192 (enables spinner pitch!)", "len=" + spinLen);
            BASS_ChannelSetAttribute(spinCh, 2, 0.12f);
            BASS_ChannelPlay(spinCh, false);
            for (int p = 0; p <= 5; p++)
            {
                BASS_ChannelSetAttribute(spinCh, 1, 20000.0f + 16000.0f * p);
                Thread.Sleep(20);
            }
            Assert(BASS_ChannelIsActive(spinCh) == 1, "Looping spinner stays active across dynamic 20k->100k Hz sweep");
            BASS_ChannelPause(spinCh);
            Assert(BASS_ChannelIsActive(spinCh) == 3, "Looping spinner pauses cleanly (active==3)");
            BASS_ChannelStop(spinCh);
            Assert(BASS_ChannelIsActive(spinCh) == 0, "Looping spinner stops cleanly (active==0)");

            CheckPlaybackBoundaries(tempo);
            CheckDevicePlayback(tempo, spinSample);

            // Cleanup
            BASS_ChannelStop(tempo);
            BASS_StreamFree(tempo);
            BASS_StreamFree(rev);
            BASS_StreamFree(dec);
            BASS_SampleFree(spinSample);
            BASS_SampleFree(hs);
            CheckPushStream();
            CheckStreamCapacity();
            Assert(BASS_Free(), "BASS_Free() releases ASIO cleanly");
            Assert(!OsuAsio_IsAsioRunning(), "ASIO driver stopped after BASS_Free()");
            Assert(!BASS_Pause() && BASS_ErrorGetCode() == 8 && !BASS_Stop() && BASS_ErrorGetCode() == 8 &&
                !BASS_Start() && BASS_ErrorGetCode() == 8, "Device controls require BASS_Init");

            GC.KeepAlive(procs);
            CheckIpcAndCleanup();

            Console.WriteLine(failures == 0 ? "\nALL INTEGRATION TESTS PASSED (0 FAILURES)!" : "\nFAILED TESTS: " + failures);
            return failures == 0 ? 0 : 1;
        }
    }
}
