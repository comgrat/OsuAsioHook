using System;
using System.IO;
using System.IO.MemoryMappedFiles;
using System.Runtime.InteropServices;
using System.Text;
using System.Threading;

namespace OsuAsioControl
{
    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    public unsafe struct OsuAsioSharedState
    {
        public uint magic;
        public uint version;

        public uint configSeq;
        public uint commandFlags;

        public fixed byte driverName[128];
        public int preferredSampleRate;
        public int preferredBufferSize;
        public float masterVolume;
        public float musicVolumeTrim;
        public float hitsoundVolumeTrim;
        public float latencyCompensationMs;
        public int autoCompensateLatency;
        public int enableSoftLimiter;
        public int resamplerQuality;
        public int useTimeInfoSync;
        public int outputChannelOffset;
        public int nativeMusic;

        public uint telemetrySeq;
        public uint hookAttached;
        public uint osuPid;
        public uint asioRunning;
        public int asioErrorCode;
        public int activeNativeMusic;

        public fixed byte activeDriverName[128];
        public fixed byte lastErrorMsg[256];

        public double sampleRate;
        public int bufferSize;
        public int minBufferSize;
        public int maxBufferSize;
        public int preferredDriverBufSize;
        public int bufferGranularity;
        public int inputLatencySamples;
        public int outputLatencySamples;
        public int sampleType;
        public int outputChannelCount;

        public float peakL;
        public float peakR;
        public float musicPeakL;
        public float musicPeakR;
        public float sfxPeakL;
        public float sfxPeakR;
        public float cpuLoadPercent;

        public int activeSampleVoices;
        public int loadedSampleCount;
        public int activeMusicStreams;
        public int musicPlaying;
        public double musicPositionMs;
        public double musicLengthMs;
        public float musicRateRatio;
        public float musicEffectiveFreq;

        public ulong callbackCount;
        public uint xrunCount;
        public uint hookedBassCount;
        public uint hookedBassFxCount;
        public ulong lastHeartbeatMs;
    }

    public class UserConfig
    {
        public string OsuExePath = "";
        public bool AutoWatchProcess = true;
        public bool DarkMode = false;
        public string DriverName = "";
        public int SampleRate = 0;
        public int BufferSize = -1; // -1 = Hardware Minimum, 0 = Driver Preferred, >0 = Exact samples
        public int OutputChannelOffset = 0;
        public bool NativeMusic = true;
        public float MasterVolume = 1.0f;
        public float MusicVolumeTrim = 1.0f;
        public float HitsoundVolumeTrim = 1.0f;
        public float LatencyCompensationMs = 0.0f;
        public bool AutoCompensateLatency = true;
        public bool EnableSoftLimiter = true;
        public int ResamplerQuality = 1;
    }

    public class SharedIpcClient : IDisposable
    {
        public const uint Magic = 0x4F534148u;
        public const uint Version = 2u;
        public const string ShmName = @"Local\OsuAsioBridge_SharedState_V2";
        public const string EventName = @"Local\OsuAsioBridge_CmdEvent_V2";

        public const uint CmdOpenControlPanel = 1u << 0;
        public const uint CmdReinitAsio = 1u << 1;
        public const uint CmdResetXruns = 1u << 2;
        public const uint CmdPlayTestTone = 1u << 3;

        private MemoryMappedFile _mmf;
        private MemoryMappedViewAccessor _view;
        private EventWaitHandle _cmdEvent;
        private readonly string _iniPath;

        [DllImport("kernel32.dll", CharSet = CharSet.Ansi)]
        private static extern int GetPrivateProfileStringA(string section, string key, string defVal, StringBuilder retVal, int size, string filePath);

        [DllImport("kernel32.dll", CharSet = CharSet.Ansi)]
        private static extern bool WritePrivateProfileStringA(string section, string key, string val, string filePath);

        public SharedIpcClient(string iniPath) : this(iniPath, ShmName, EventName) {}

        internal SharedIpcClient(string iniPath, string mappingName, string eventName)
        {
            _iniPath = iniPath;
            int size = Marshal.SizeOf(typeof(OsuAsioSharedState));
            _mmf = MemoryMappedFile.CreateOrOpen(mappingName, size, MemoryMappedFileAccess.ReadWrite);
            _view = _mmf.CreateViewAccessor(0, size, MemoryMappedFileAccess.ReadWrite);
            _cmdEvent = new EventWaitHandle(false, EventResetMode.AutoReset, eventName);

            OsuAsioSharedState st;
            _view.Read(0, out st);
            if (st.magic != Magic || st.version != Version)
            {
                st = new OsuAsioSharedState
                {
                    magic = Magic,
                    version = Version,
                    nativeMusic = 1,
                    masterVolume = 1.0f,
                    musicVolumeTrim = 1.0f,
                    hitsoundVolumeTrim = 1.0f,
                    autoCompensateLatency = 1,
                    enableSoftLimiter = 1,
                    resamplerQuality = 1,
                    useTimeInfoSync = 1
                };
                _view.Write(0, ref st);
            }
        }

        public string IniPath { get { return _iniPath; } }

        public OsuAsioSharedState ReadState()
        {
            OsuAsioSharedState st;
            _view.Read(0, out st);
            return st;
        }

        public unsafe void PushConfig(UserConfig cfg, uint extraCommandFlags = 0)
        {
            byte* ptr = null;
            _view.SafeMemoryMappedViewHandle.AcquirePointer(ref ptr);
            try
            {
                OsuAsioSharedState* st = (OsuAsioSharedState*)(ptr + _view.PointerOffset);

                byte[] drvBytes = Encoding.ASCII.GetBytes(cfg.DriverName ?? "");
                for (int i = 0; i < 128; i++)
                {
                    st->driverName[i] = (i < drvBytes.Length && i < 127) ? drvBytes[i] : (byte)0;
                }

                st->preferredSampleRate = cfg.SampleRate;
                st->preferredBufferSize = cfg.BufferSize;
                st->outputChannelOffset = cfg.OutputChannelOffset;
                st->nativeMusic = cfg.NativeMusic ? 1 : 0;
                st->masterVolume = cfg.MasterVolume;
                st->musicVolumeTrim = cfg.MusicVolumeTrim;
                st->hitsoundVolumeTrim = cfg.HitsoundVolumeTrim;
                st->latencyCompensationMs = cfg.LatencyCompensationMs;
                st->autoCompensateLatency = cfg.AutoCompensateLatency ? 1 : 0;
                st->enableSoftLimiter = cfg.EnableSoftLimiter ? 1 : 0;
                st->resamplerQuality = cfg.ResamplerQuality;
                st->useTimeInfoSync = 1;
                Interlocked.Increment(ref *(int*)&st->configSeq);
                AddCommands(st, extraCommandFlags);
            }
            finally { _view.SafeMemoryMappedViewHandle.ReleasePointer(); }
            _cmdEvent.Set();
        }

        private static unsafe void AddCommands(OsuAsioSharedState* st, uint flags)
        {
            if (flags == 0) return;
            int* word = (int*)&st->commandFlags;
            int before;
            do { before = Volatile.Read(ref *word); }
            while (Interlocked.CompareExchange(ref *word, before | (int)flags, before) != before);
        }

        public unsafe void SendCommand(uint commandFlags)
        {
            byte* ptr = null;
            _view.SafeMemoryMappedViewHandle.AcquirePointer(ref ptr);
            try { AddCommands((OsuAsioSharedState*)(ptr + _view.PointerOffset), commandFlags); }
            finally { _view.SafeMemoryMappedViewHandle.ReleasePointer(); }
            _cmdEvent.Set();
        }

        public static unsafe string ReadFixedString(byte* ptr, int maxLen)
        {
            int len = 0;
            while (len < maxLen && ptr[len] != 0) len++;
            if (len == 0) return "";
            byte[] buf = new byte[len];
            Marshal.Copy((IntPtr)ptr, buf, 0, len);
            return Encoding.UTF8.GetString(buf);
        }

        public UserConfig LoadIni(string defaultOsuPath)
        {
            var cfg = new UserConfig();
            cfg.OsuExePath = defaultOsuPath;
            if (!File.Exists(_iniPath)) return cfg;

            cfg.OsuExePath = ReadIniStr("General", "OsuExePath", defaultOsuPath);
            cfg.AutoWatchProcess = ReadIniInt("General", "AutoWatchProcess", 1) != 0;
            cfg.DarkMode = ReadIniInt("General", "DarkMode", 0) != 0;
            cfg.DriverName = ReadIniStr("ASIO", "DriverName", "");
            cfg.SampleRate = ReadIniInt("ASIO", "SampleRate", 0);
            cfg.BufferSize = ReadIniInt("ASIO", "BufferSize", -1);
            cfg.OutputChannelOffset = ReadIniInt("ASIO", "OutputChannelOffset", 0);
            cfg.NativeMusic = ReadIniInt("Audio", "NativeMusic", 1) != 0;
            // osu! controls volume and manual offset. Ignore old panel gains and offsets.
            // SaveIni writes these defaults back for native readers of the same file.
            cfg.AutoCompensateLatency = ReadIniInt("Audio", "AutoCompensateLatency", 1) != 0;
            cfg.EnableSoftLimiter = ReadIniInt("Audio", "EnableSoftLimiter", 1) != 0;
            cfg.ResamplerQuality = ReadIniInt("Audio", "ResamplerQuality", 1);
            return cfg;
        }

        public void SaveDarkMode(bool dark)
        {
            WritePrivateProfileStringA("General", "DarkMode", dark ? "1" : "0", _iniPath);
        }

        public void SaveIni(UserConfig cfg)
        {
            var inv = System.Globalization.CultureInfo.InvariantCulture;
            WritePrivateProfileStringA("General", "OsuExePath", cfg.OsuExePath ?? "", _iniPath);
            WritePrivateProfileStringA("General", "AutoWatchProcess", cfg.AutoWatchProcess ? "1" : "0", _iniPath);
            SaveDarkMode(cfg.DarkMode);
            WritePrivateProfileStringA("ASIO", "DriverName", cfg.DriverName ?? "", _iniPath);
            WritePrivateProfileStringA("ASIO", "SampleRate", cfg.SampleRate.ToString(inv), _iniPath);
            WritePrivateProfileStringA("ASIO", "BufferSize", cfg.BufferSize.ToString(inv), _iniPath);
            WritePrivateProfileStringA("ASIO", "OutputChannelOffset", cfg.OutputChannelOffset.ToString(inv), _iniPath);
            WritePrivateProfileStringA("Audio", "NativeMusic", cfg.NativeMusic ? "1" : "0", _iniPath);
            WritePrivateProfileStringA("Audio", "MasterVolume", cfg.MasterVolume.ToString("0.000", inv), _iniPath);
            WritePrivateProfileStringA("Audio", "MusicVolumeTrim", cfg.MusicVolumeTrim.ToString("0.000", inv), _iniPath);
            WritePrivateProfileStringA("Audio", "HitsoundVolumeTrim", cfg.HitsoundVolumeTrim.ToString("0.000", inv), _iniPath);
            WritePrivateProfileStringA("Audio", "LatencyCompensationMs", cfg.LatencyCompensationMs.ToString("0.00", inv), _iniPath);
            WritePrivateProfileStringA("Audio", "AutoCompensateLatency", cfg.AutoCompensateLatency ? "1" : "0", _iniPath);
            WritePrivateProfileStringA("Audio", "EnableSoftLimiter", cfg.EnableSoftLimiter ? "1" : "0", _iniPath);
            WritePrivateProfileStringA("Audio", "ResamplerQuality", cfg.ResamplerQuality.ToString(inv), _iniPath);
        }

        private string ReadIniStr(string sec, string key, string def)
        {
            var sb = new StringBuilder(512);
            GetPrivateProfileStringA(sec, key, def, sb, sb.Capacity, _iniPath);
            return sb.ToString();
        }

        private int ReadIniInt(string sec, string key, int def)
        {
            string s = ReadIniStr(sec, key, "");
            int v;
            return int.TryParse(s, out v) ? v : def;
        }

        public void Dispose()
        {
            if (_cmdEvent != null) { _cmdEvent.Dispose(); _cmdEvent = null; }
            if (_view != null) { _view.Dispose(); _view = null; }
            if (_mmf != null) { _mmf.Dispose(); _mmf = null; }
        }
    }
}
