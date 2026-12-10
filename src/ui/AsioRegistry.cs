using System;
using System.Collections.Generic;
using System.IO;
using System.Runtime.InteropServices;
using System.Text;
using Microsoft.Win32;

namespace OsuAsioControl
{
    public class AsioDriverInfo
    {
        public string Name;
        public string Clsid;
        public string DllPath;
        public override string ToString() { return Name; }
    }

    public class ProbeResult
    {
        public bool Success;
        public string ActiveDriverName;
        public double SampleRate;
        public int BufferSize;
        public int LatencySamples;
        public int SampleType;
        public string ErrorMsg;
    }

    public class DriverCapsResult
    {
        public bool Valid;
        public string ActiveDriverName;
        public double SampleRate;
        public int MinBuf;
        public int MaxBuf;
        public int PrefBuf;
        public int Granularity;
        public int OutputChannels;
        public int SampleType;
        public string ErrorMsg;
    }

    public static class AsioRegistry
    {
        [DllImport("OsuAsioHook.dll", CallingConvention = CallingConvention.StdCall, CharSet = CharSet.Ansi)]
        private static extern bool OsuAsio_QueryDriverCaps(
            string driverName,
            out double outSampleRate,
            out int outMinBuf,
            out int outMaxBuf,
            out int outPrefBuf,
            out int outGranularity,
            out int outChannels,
            out int outSampleType,
            StringBuilder outActiveName,
            int outActiveNameLen,
            StringBuilder outErrMsg,
            int outErrMsgLen);
        [DllImport("OsuAsioHook.dll", CallingConvention = CallingConvention.StdCall, CharSet = CharSet.Ansi)]
        private static extern bool OsuAsio_ProbeDriver(
            string driverName,
            int reqSampleRate,
            int reqBufferSize,
            out double outSampleRate,
            out int outBufferSize,
            out int outLatencySamples,
            out int outSampleType,
            StringBuilder outActiveName,
            int outActiveNameLen,
            StringBuilder outErrMsg,
            int outErrMsgLen);

        [DllImport("OsuAsioHook.dll", CallingConvention = CallingConvention.StdCall, CharSet = CharSet.Ansi)]
        private static extern bool OsuAsio_StandaloneTestChime(
            string driverName,
            int reqSampleRate,
            int reqBufferSize,
            out double outSampleRate,
            out int outBufferSize,
            out int outLatencySamples,
            out int outSampleType,
            StringBuilder outActiveName,
            int outActiveNameLen,
            StringBuilder outErrMsg,
            int outErrMsgLen);

        [DllImport("OsuAsioHook.dll", CallingConvention = CallingConvention.StdCall, CharSet = CharSet.Ansi)]
        private static extern bool OsuAsio_StandaloneControlPanel(string driverName);

        public static List<AsioDriverInfo> Enumerate32BitDrivers()
        {
            var result = new List<AsioDriverInfo>();
            try
            {
                using (var asioKey = Registry.LocalMachine.OpenSubKey(@"SOFTWARE\ASIO"))
                {
                    if (asioKey == null) return result;
                    foreach (string sub in asioKey.GetSubKeyNames())
                    {
                        using (var drvKey = asioKey.OpenSubKey(sub))
                        {
                            if (drvKey == null) continue;
                            string clsid = drvKey.GetValue("CLSID") as string;
                            string desc = drvKey.GetValue("Description") as string;
                            if (string.IsNullOrWhiteSpace(clsid)) continue;

                            string dllPath = null;
                            using (var inproc = Registry.ClassesRoot.OpenSubKey(@"CLSID\" + clsid + @"\InprocServer32"))
                            {
                                if (inproc != null) dllPath = inproc.GetValue("") as string;
                            }

                            if (!string.IsNullOrWhiteSpace(dllPath) && File.Exists(dllPath))
                            {
                                result.Add(new AsioDriverInfo
                                {
                                    Name = string.IsNullOrWhiteSpace(desc) ? sub : desc,
                                    Clsid = clsid,
                                    DllPath = dllPath
                                });
                            }
                        }
                    }
                }
            }
            catch { }
            return result;
        }

        public static ProbeResult RunStandaloneChime(string driverName, int sampleRate, int bufferSize)
        {
            var res = new ProbeResult();
            try
            {
                var activeSb = new StringBuilder(128);
                var errSb = new StringBuilder(256);
                res.Success = OsuAsio_StandaloneTestChime(
                    driverName ?? "",
                    sampleRate,
                    bufferSize,
                    out res.SampleRate,
                    out res.BufferSize,
                    out res.LatencySamples,
                    out res.SampleType,
                    activeSb, activeSb.Capacity,
                    errSb, errSb.Capacity);
                res.ActiveDriverName = activeSb.ToString();
                res.ErrorMsg = errSb.ToString();
            }
            catch (Exception ex)
            {
                res.Success = false;
                res.ErrorMsg = ex.Message;
            }
            return res;
        }

        public static bool OpenStandaloneControlPanel(string driverName)
        {
            try { return OsuAsio_StandaloneControlPanel(driverName ?? ""); }
            catch { return false; }
        }

        public static DriverCapsResult QueryDriverCaps(string driverName)
        {
            var res = new DriverCapsResult();
            try
            {
                var nameSb = new StringBuilder(128);
                var errSb = new StringBuilder(256);
                res.Valid = OsuAsio_QueryDriverCaps(
                    driverName ?? "",
                    out res.SampleRate,
                    out res.MinBuf,
                    out res.MaxBuf,
                    out res.PrefBuf,
                    out res.Granularity,
                    out res.OutputChannels,
                    out res.SampleType,
                    nameSb, nameSb.Capacity,
                    errSb, errSb.Capacity);
                res.ActiveDriverName = nameSb.ToString();
                res.ErrorMsg = errSb.ToString();
            }
            catch (Exception ex)
            {
                res.Valid = false;
                res.ErrorMsg = ex.Message;
            }
            return res;
        }

        public static string FormatSampleType(int st)
        {
            switch (st)
            {
                case 0: return "Int16MSB";
                case 1: return "Int24MSB";
                case 2: return "Int32MSB";
                case 3: return "Float32MSB";
                case 4: return "Float64MSB";
                case 8: return "Int32MSB16";
                case 9: return "Int32MSB18";
                case 10: return "Int32MSB20";
                case 11: return "Int32MSB24";
                case 16: return "Int16LSB";
                case 17: return "Int24LSB";
                case 18: return "Int32LSB";
                case 19: return "Float32LSB";
                case 20: return "Float64LSB";
                case 24: return "Int32LSB16";
                case 25: return "Int32LSB18";
                case 26: return "Int32LSB20";
                case 27: return "Int32LSB24";
                default: return "Type#" + st;
            }
        }
    }
}
