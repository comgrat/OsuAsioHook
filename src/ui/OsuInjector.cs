using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Runtime.InteropServices;
using System.Text;
using System.Threading;
using Microsoft.Win32;

namespace OsuAsioControl
{
    public static class OsuInjector
    {
        private const uint CREATE_SUSPENDED = 0x00000004;
        private const uint PROCESS_ALL_ACCESS = 0x001F0FFF;
        private const uint PROCESS_QUERY_LIMITED_INFORMATION = 0x1000;
        private const uint MEM_COMMIT = 0x00001000;
        private const uint MEM_RESERVE = 0x00002000;
        private const uint MEM_RELEASE = 0x00008000;
        private const uint PAGE_READWRITE = 0x04;
        private const uint TH32CS_SNAPPROCESS = 0x00000002;
        private const uint TH32CS_SNAPMODULE = 0x00000008;
        private const uint TH32CS_SNAPMODULE32 = 0x00000010;
        private static readonly IntPtr INVALID_HANDLE_VALUE = new IntPtr(-1);

        [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
        private struct STARTUPINFO
        {
            public int cb;
            public string lpReserved;
            public string lpDesktop;
            public string lpTitle;
            public int dwX, dwY, dwXSize, dwYSize;
            public int dwXCountChars, dwYCountChars, dwFillAttribute, dwFlags;
            public short wShowWindow, cbReserved2;
            public IntPtr lpReserved2, hStdInput, hStdOutput, hStdError;
        }

        [StructLayout(LayoutKind.Sequential)]
        private struct PROCESS_INFORMATION
        {
            public IntPtr hProcess;
            public IntPtr hThread;
            public uint dwProcessId;
            public uint dwThreadId;
        }

        [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
        private struct PROCESSENTRY32W
        {
            public uint dwSize;
            public uint cntUsage;
            public uint th32ProcessID;
            public IntPtr th32DefaultHeapID;
            public uint th32ModuleID;
            public uint cntThreads;
            public uint th32ParentProcessID;
            public int pcPriClassBase;
            public uint dwFlags;
            [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 260)]
            public string szExeFile;
        }

        [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
        private struct MODULEENTRY32W
        {
            public uint dwSize;
            public uint th32ModuleID;
            public uint th32ProcessID;
            public uint GlblcntUsage;
            public uint ProccntUsage;
            public IntPtr modBaseAddr;
            public uint modBaseSize;
            public IntPtr hModule;
            [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 256)]
            public string szModule;
            [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 260)]
            public string szExePath;
        }

        [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
        private static extern bool CreateProcessW(
            string lpApplicationName,
            string lpCommandLine,
            IntPtr lpProcessAttributes,
            IntPtr lpThreadAttributes,
            bool bInheritHandles,
            uint dwCreationFlags,
            IntPtr lpEnvironment,
            string lpCurrentDirectory,
            ref STARTUPINFO lpStartupInfo,
            out PROCESS_INFORMATION lpProcessInformation);

        [DllImport("kernel32.dll", SetLastError = true)]
        private static extern IntPtr OpenProcess(uint dwDesiredAccess, bool bInheritHandle, uint dwProcessId);

        [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
        private static extern bool QueryFullProcessImageNameW(IntPtr hProcess, uint dwFlags, StringBuilder lpExeName, ref uint lpdwSize);

        [DllImport("kernel32.dll", SetLastError = true)]
        private static extern IntPtr CreateToolhelp32Snapshot(uint dwFlags, uint th32ProcessID);

        [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
        private static extern bool Process32FirstW(IntPtr hSnapshot, ref PROCESSENTRY32W lppe);

        [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
        private static extern bool Process32NextW(IntPtr hSnapshot, ref PROCESSENTRY32W lppe);

        [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
        private static extern bool Module32FirstW(IntPtr hSnapshot, ref MODULEENTRY32W lpme);

        [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
        private static extern bool Module32NextW(IntPtr hSnapshot, ref MODULEENTRY32W lpme);

        [DllImport("kernel32.dll", SetLastError = true)]
        private static extern IntPtr VirtualAllocEx(IntPtr hProcess, IntPtr lpAddress, uint dwSize, uint flAllocationType, uint flProtect);

        [DllImport("kernel32.dll", SetLastError = true)]
        private static extern bool VirtualFreeEx(IntPtr hProcess, IntPtr lpAddress, uint dwSize, uint dwFreeType);

        [DllImport("kernel32.dll", SetLastError = true)]
        private static extern bool WriteProcessMemory(IntPtr hProcess, IntPtr lpBaseAddress, byte[] lpBuffer, uint nSize, out UIntPtr lpNumberOfBytesWritten);

        [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
        private static extern IntPtr GetModuleHandleW(string lpModuleName);

        [DllImport("kernel32.dll", CharSet = CharSet.Ansi, SetLastError = true)]
        private static extern IntPtr GetProcAddress(IntPtr hModule, string procName);

        [DllImport("kernel32.dll", SetLastError = true)]
        private static extern IntPtr CreateRemoteThread(IntPtr hProcess, IntPtr lpThreadAttributes, uint dwStackSize, IntPtr lpStartAddress, IntPtr lpParameter, uint dwCreationFlags, out uint lpThreadId);

        [DllImport("kernel32.dll", SetLastError = true)]
        private static extern uint WaitForSingleObject(IntPtr hHandle, uint dwMilliseconds);

        [DllImport("kernel32.dll", SetLastError = true)]
        private static extern bool GetExitCodeThread(IntPtr hThread, out uint lpExitCode);

        [DllImport("kernel32.dll", SetLastError = true)]
        private static extern uint ResumeThread(IntPtr hThread);

        [DllImport("kernel32.dll", SetLastError = true)]
        private static extern bool TerminateProcess(IntPtr hProcess, uint uExitCode);

        [DllImport("kernel32.dll", SetLastError = true)]
        private static extern bool CloseHandle(IntPtr hObject);

        // Both editions are named osu!.exe. The .NET apphost in lazer ships a
        // runtimeconfig file, while stable uses the desktop .NET Framework.
        internal static bool IsStablePath(string path)
        {
            return File.Exists(path) &&
                string.Equals(Path.GetFileName(path), "osu!.exe", StringComparison.OrdinalIgnoreCase) &&
                !File.Exists(Path.ChangeExtension(path, "runtimeconfig.json"));
        }

        public static uint FindRunningOsuPid()
        {
            IntPtr snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
            if (snap == INVALID_HANDLE_VALUE || snap == IntPtr.Zero) return 0;
            try
            {
                PROCESSENTRY32W pe = new PROCESSENTRY32W();
                pe.dwSize = (uint)Marshal.SizeOf(typeof(PROCESSENTRY32W));
                if (Process32FirstW(snap, ref pe))
                {
                    do
                    {
                        if (string.Equals(pe.szExeFile, "osu!.exe", StringComparison.OrdinalIgnoreCase) &&
                            IsStablePath(GetProcessExePath(pe.th32ProcessID)))
                        {
                            return pe.th32ProcessID;
                        }
                    } while (Process32NextW(snap, ref pe));
                }
            }
            finally
            {
                CloseHandle(snap);
            }
            return 0;
        }

        public static string GetProcessExePath(uint pid)
        {
            if (pid == 0) return "";
            IntPtr h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, false, pid);
            if (h == IntPtr.Zero) return "";
            try
            {
                var sb = new StringBuilder(512);
                uint sz = (uint)sb.Capacity;
                if (QueryFullProcessImageNameW(h, 0, sb, ref sz))
                {
                    return sb.ToString();
                }
            }
            finally
            {
                CloseHandle(h);
            }
            return "";
        }

        public static bool IsModuleLoadedInProcess(uint pid, string moduleFileName)
        {
            IntPtr snap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, pid);
            if (snap == INVALID_HANDLE_VALUE || snap == IntPtr.Zero) return false;
            try
            {
                MODULEENTRY32W me = new MODULEENTRY32W();
                me.dwSize = (uint)Marshal.SizeOf(typeof(MODULEENTRY32W));
                if (Module32FirstW(snap, ref me))
                {
                    do
                    {
                        if (string.Equals(me.szModule, moduleFileName, StringComparison.OrdinalIgnoreCase))
                            return true;
                    } while (Module32NextW(snap, ref me));
                }
            }
            finally
            {
                CloseHandle(snap);
            }
            return false;
        }

        // Zero-config automatic discovery of osu!.exe without manual user input
        public static string AutoDiscoverOsuExePath(string baseDir, string savedPath)
        {
            // 1. Live running osu!.exe process path (highest accuracy!)
            uint livePid = FindRunningOsuPid();
            if (livePid != 0)
            {
                string livePath = GetProcessExePath(livePid);
                if (IsStablePath(livePath)) return livePath;
            }

            // 2. Previously discovered / saved valid path
            if (IsStablePath(savedPath)) return savedPath;

            // 3. Windows Registry osu:// protocol handler (set automatically by osu!stable installer)
            string regPath = TryReadOsuPathFromRegistry();
            if (!string.IsNullOrEmpty(regPath) && File.Exists(regPath)) return regPath;

            // 4. Relative sibling/parent folders & standard AppData location
            string[] candidates = new[]
            {
                Path.GetFullPath(Path.Combine(baseDir, @"..\..\osu!.exe")),
                Path.GetFullPath(Path.Combine(baseDir, @"..\osu!.exe")),
                Path.Combine(baseDir, "osu!.exe"),
                Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), @"osu!\osu!.exe")
            };
            foreach (string c in candidates)
            {
                if (IsStablePath(c)) return c;
            }
            return "";
        }

        private static string TryReadOsuPathFromRegistry()
        {
            RegistryKey[] roots = new[] { Registry.CurrentUser, Registry.ClassesRoot };
            string[] subKeys = new[]
            {
                @"Software\Classes\osu\shell\open\command",
                @"osu\shell\open\command",
                @"Software\Classes\osustable.File.osz\shell\open\command",
                @"osustable.File.osz\shell\open\command"
            };
            foreach (var root in roots)
            {
                foreach (var sub in subKeys)
                {
                    try
                    {
                        using (var k = root.OpenSubKey(sub))
                        {
                            if (k == null) continue;
                            string cmd = k.GetValue("") as string;
                            string parsed = ExtractExeFromCommand(cmd);
                            if (IsStablePath(parsed)) return parsed;
                        }
                    }
                    catch { }
                }
            }
            return "";
        }

        private static string ExtractExeFromCommand(string cmd)
        {
            if (string.IsNullOrWhiteSpace(cmd)) return "";
            cmd = cmd.Trim();
            if (cmd.StartsWith("\""))
            {
                int end = cmd.IndexOf('"', 1);
                if (end > 1) return cmd.Substring(1, end - 1);
            }
            int exeIdx = cmd.IndexOf(".exe", StringComparison.OrdinalIgnoreCase);
            if (exeIdx > 0) return cmd.Substring(0, exeIdx + 4).Trim('"');
            return "";
        }

        public static bool LaunchAndInject(string osuExePath, string hookDllPath, out uint pid, out string error)
        {
            pid = 0;
            error = "";

            if (string.IsNullOrWhiteSpace(osuExePath) || !File.Exists(osuExePath))
            {
                error = "Could not locate osu!.exe automatically. Just launch osu! normally — Auto-Hook will catch it automatically!";
                return false;
            }
            if (!File.Exists(hookDllPath))
            {
                error = "OsuAsioHook.dll not found at: " + hookDllPath;
                return false;
            }

            string workDir = Path.GetDirectoryName(osuExePath);
            STARTUPINFO si = new STARTUPINFO();
            si.cb = Marshal.SizeOf(typeof(STARTUPINFO));
            PROCESS_INFORMATION pi;

            if (!CreateProcessW(osuExePath, "\"" + osuExePath + "\"", IntPtr.Zero, IntPtr.Zero, false,
                CREATE_SUSPENDED, IntPtr.Zero, workDir, ref si, out pi))
            {
                error = "CreateProcess failed (Win32 error " + Marshal.GetLastWin32Error() + ")";
                return false;
            }

            try
            {
                if (!InjectIntoHandle(pi.hProcess, hookDllPath, out error))
                {
                    TerminateProcess(pi.hProcess, 1);
                    return false;
                }

                ResumeThread(pi.hThread);
                pid = pi.dwProcessId;
                return true;
            }
            finally
            {
                CloseHandle(pi.hThread);
                CloseHandle(pi.hProcess);
            }
        }

        public static bool AttachAndInject(uint pid, string hookDllPath, out string error)
        {
            error = "";
            if (!File.Exists(hookDllPath))
            {
                error = "OsuAsioHook.dll not found at: " + hookDllPath;
                return false;
            }
            if (IsModuleLoadedInProcess(pid, Path.GetFileName(hookDllPath)))
            {
                return true;
            }

            IntPtr hProc = OpenProcess(PROCESS_ALL_ACCESS, false, pid);
            if (hProc == IntPtr.Zero)
            {
                error = "OpenProcess failed (Win32 error " + Marshal.GetLastWin32Error() + "). Run OsuAsioControl as admin if osu! is elevated.";
                return false;
            }
            try
            {
                return InjectIntoHandle(hProc, hookDllPath, out error);
            }
            finally
            {
                CloseHandle(hProc);
            }
        }

        internal static bool WorkerFinished(uint waitResult) { return waitResult == 0; }

        private static bool InjectIntoHandle(IntPtr hProcess, string hookDllPath, out string error)
        {
            error = "";
            string fullDll = Path.GetFullPath(hookDllPath);
            byte[] pathBytes = Encoding.Unicode.GetBytes(fullDll + "\0");

            IntPtr remoteMem = VirtualAllocEx(hProcess, IntPtr.Zero, (uint)pathBytes.Length, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
            if (remoteMem == IntPtr.Zero)
            {
                error = "VirtualAllocEx failed (Win32 error " + Marshal.GetLastWin32Error() + ")";
                return false;
            }

            bool bufferInUse = false;
            try
            {
                UIntPtr written;
                if (!WriteProcessMemory(hProcess, remoteMem, pathBytes, (uint)pathBytes.Length, out written))
                {
                    error = "WriteProcessMemory failed (Win32 error " + Marshal.GetLastWin32Error() + ")";
                    return false;
                }

                IntPtr hKernel = GetModuleHandleW("kernel32.dll");
                IntPtr pLoadLibW = GetProcAddress(hKernel, "LoadLibraryW");
                if (pLoadLibW == IntPtr.Zero)
                {
                    error = "Failed to resolve kernel32!LoadLibraryW";
                    return false;
                }

                uint tid;
                IntPtr hThread = CreateRemoteThread(hProcess, IntPtr.Zero, 0, pLoadLibW, remoteMem, 0, out tid);
                if (hThread == IntPtr.Zero)
                {
                    error = "CreateRemoteThread failed (Win32 error " + Marshal.GetLastWin32Error() + ")";
                    return false;
                }

                try
                {
                    bufferInUse = true;
                    uint wait = WaitForSingleObject(hThread, 10000);
                    bufferInUse = !WorkerFinished(wait);
                    if (wait != 0)
                    {
                        error = "Timed out waiting for remote LoadLibraryW.";
                        return false;
                    }
                    uint exitCode = 0;
                    GetExitCodeThread(hThread, out exitCode);
                    if (exitCode == 0)
                    {
                        error = "Remote LoadLibraryW returned NULL (failed to load OsuAsioHook.dll).";
                        return false;
                    }
                    return true;
                }
                finally
                {
                    CloseHandle(hThread);
                }
            }
            finally
            {
                // On timeout or failed wait, the target still owns this small allocation
                // until process exit. Reclaiming it here races the outstanding reader.
                if (!bufferInUse) VirtualFreeEx(hProcess, remoteMem, 0, MEM_RELEASE);
            }
        }
    }

    // Ultra-lightweight 25ms background watcher that automatically hooks osu!.exe the moment it launches!
    public class OsuProcessWatcher : IDisposable
    {
        private readonly string _hookDllPath;
        private readonly Func<bool> _isEnabled;
        private readonly Action<uint, string, bool, string> _onInjectResult;
        private readonly HashSet<uint> _attemptedPids = new HashSet<uint>();
        private volatile bool _stop;
        private Thread _thread;

        public OsuProcessWatcher(string hookDllPath, Func<bool> isEnabled, Action<uint, string, bool, string> onInjectResult)
        {
            _hookDllPath = hookDllPath;
            _isEnabled = isEnabled;
            _onInjectResult = onInjectResult;
        }

        public void Start()
        {
            if (_thread != null) return;
            _stop = false;
            _thread = new Thread(RunLoop) { IsBackground = true, Name = "OsuAutoHookWatcher" };
            _thread.Start();
        }

        public void MarkPidHandled(uint pid)
        {
            lock (_attemptedPids) { _attemptedPids.Add(pid); }
        }

        private void RunLoop()
        {
            while (!_stop)
            {
                try
                {
                    if (_isEnabled())
                    {
                        uint pid = OsuInjector.FindRunningOsuPid();
                        if (pid != 0)
                        {
                            bool alreadyTried;
                            lock (_attemptedPids) { alreadyTried = _attemptedPids.Contains(pid); }

                            if (!alreadyTried)
                            {
                                lock (_attemptedPids) { _attemptedPids.Add(pid); }
                                string exePath = OsuInjector.GetProcessExePath(pid);

                                // Give brand-new process a tiny moment (30ms) so kernel32 is initialized before CreateRemoteThread
                                Thread.Sleep(30);
                                string err;
                                bool ok = OsuInjector.AttachAndInject(pid, _hookDllPath, out err);
                                if (!ok)
                                {
                                    // Retry once after 120ms in case process was still in early loader init
                                    Thread.Sleep(120);
                                    ok = OsuInjector.AttachAndInject(pid, _hookDllPath, out err);
                                }
                                if (_onInjectResult != null)
                                {
                                    _onInjectResult(pid, exePath, ok, err);
                                }
                            }
                        }
                        else
                        {
                            // Clear history once osu! exits so next launch is automatically caught!
                            lock (_attemptedPids)
                            {
                                if (_attemptedPids.Count > 0) _attemptedPids.Clear();
                            }
                        }
                    }
                }
                catch { }

                Thread.Sleep(25);
            }
        }

        public void Dispose()
        {
            _stop = true;
            if (_thread != null)
            {
                try { _thread.Join(500); } catch { }
                _thread = null;
            }
        }
    }
}
