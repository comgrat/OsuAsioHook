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

    public static class AsioRegistry
    {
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
    }
}
