using System;
using System.Diagnostics;
using System.Drawing;
using System.IO;
using System.Threading.Tasks;
using System.Windows.Forms;

namespace OsuAsioControl
{
    public partial class MainForm : Form
    {
        private readonly SharedIpcClient _ipc;
        private UserConfig _cfg;
        private readonly string _binDir;
        private readonly string _hookDllPath;
        private OsuProcessWatcher _watcher;

        private Timer _pollTimer;
        private bool _suppressEvents;
        private bool _isHookAlive;
        private bool _isAsioRunning;

        private int _capsRequest;
        private string _lastNotice;

        public MainForm()
        {
            string asmLoc = typeof(MainForm).Assembly.Location;
            _binDir = !string.IsNullOrEmpty(asmLoc) ? Path.GetDirectoryName(asmLoc) : AppDomain.CurrentDomain.BaseDirectory;
            _hookDllPath = Path.Combine(_binDir, "OsuAsioHook.dll");

            _ipc = new SharedIpcClient(Path.Combine(_binDir, "config.ini"));
            _cfg = _ipc.LoadIni("");
            _cfg.OsuExePath = OsuInjector.AutoDiscoverOsuExePath(_binDir, _cfg.OsuExePath);

            // Keep the complete control surface reachable on scaled and smaller displays.
            var area = Screen.FromPoint(Cursor.Position).WorkingArea;
            using (var screen = Graphics.FromHwnd(IntPtr.Zero))
                InitWindow(Math.Min(screen.DpiX / 96f, Math.Min(area.Width / (float)Theme.Width, area.Height / (float)Theme.Height)));
            BuildLayout();
            PopulateDrivers();
            ApplyConfigToUi();
            ReadUiToConfig();
            _ipc.PushConfig(_cfg);

            _watcher = new OsuProcessWatcher(_hookDllPath, () => _cfg.AutoWatchProcess, OnAutoInjected);
            _watcher.Start();
            _pollTimer = new Timer { Interval = 100 };
            _pollTimer.Tick += OnPollTick;
            Shown += (s, e) =>
            {
                OnPollTick(this, EventArgs.Empty);
                _pollTimer.Start();
                if (!_isAsioRunning) QueryCapsAsync();
            };
        }

        private void OnAutoInjected(uint pid, string exePath, bool ok, string err)
        {
            if (IsDisposed || !IsHandleCreated) return;
            try
            {
                BeginInvoke((Action)(() =>
                {
                    if (!string.IsNullOrEmpty(exePath) && File.Exists(exePath))
                    {
                        _cfg.OsuExePath = exePath;
                        _ipc.SaveIni(_cfg);
                        UpdateAutoTargetLabel();
                    }
                    if (ok)
                    {
                        _ipc.PushConfig(_cfg);
                        SetFooter("已自动连接 osu!（PID " + pid + "），正在启动音频。");
                    }
                    else
                    {
                        SetFooter("自动连接失败（PID " + pid + "）  " + err);
                    }
                }));
            }
            catch { }
        }

        private void PopulateDrivers()
        {
            _suppressEvents = true;
            string prev = (_cmbDriver.SelectedItem != null) ? _cmbDriver.SelectedItem.ToString() : _cfg.DriverName;
            _cmbDriver.Items.Clear();
            _cmbDriver.Items.Add("自动选择（优先 USB 声卡）");
            var drivers = AsioRegistry.Enumerate32BitDrivers();
            int matchIdx = 0;
            for (int i = 0; i < drivers.Count; i++)
            {
                _cmbDriver.Items.Add(drivers[i].Name);
                if (!string.IsNullOrEmpty(prev) && string.Equals(drivers[i].Name, prev, StringComparison.OrdinalIgnoreCase))
                {
                    matchIdx = i + 1;
                }
            }
            _cmbDriver.SelectedIndex = matchIdx;
            _suppressEvents = false;
        }

        private async void QueryCapsAsync()
        {
            int request = ++_capsRequest;
            if (_isAsioRunning)
            {
                SetCaps("当前正在输出，应用设置后切换设备。");
                return;
            }
            string drv = _cmbDriver.SelectedIndex <= 0 ? "" : _cmbDriver.SelectedItem.ToString();
            SetCaps("正在读取驱动信息…");
            DriverCapsResult caps = await Task.Run(() => AsioRegistry.QueryDriverCaps(drv));
            if (IsDisposed || request != _capsRequest || _isAsioRunning) return;
            if (!caps.Valid)
            {
                SetCaps("驱动不可用，请检查设备连接或刷新列表。", caps.ErrorMsg);
                return;
            }

            SetCaps(BufferRange(caps.MinBuf, caps.MaxBuf, caps.PrefBuf),
                string.Format("{0}  ·  {1:0} Hz  ·  步长 {2}", caps.ActiveDriverName, caps.SampleRate, caps.Granularity));
        }

        private static string BufferRange(int min, int max, int preferred)
        {
            if (min <= 0 || max < min) return "缓冲大小由驱动决定";
            return min == max ? "固定缓冲  " + min + " 采样，可在驱动面板调整"
                : string.Format("缓冲范围  {0} – {1}  ·  推荐 {2}", min, max, preferred);
        }

        private void SetCaps(string summary, string detail = null)
        {
            _lblDriverCaps.Text = summary;
            _tips.SetToolTip(_lblDriverCaps, string.IsNullOrEmpty(detail) ? summary : detail);
        }

        private void UpdateAutoTargetLabel()
        {
            _lblAutoTarget.Text = File.Exists(_cfg.OsuExePath) ? _cfg.OsuExePath : "打开 osu! 后自动识别游戏路径";
            _tips.SetToolTip(_lblAutoTarget, _lblAutoTarget.Text);
        }

        private void ApplyConfigToUi()
        {
            _suppressEvents = true;
            _chkAutoWatch.Checked = _cfg.AutoWatchProcess;
            UpdateAutoTargetLabel();

            SelectComboByInt(_cmbSampleRate, _cfg.SampleRate);
            ApplyBufferSizeToCombo(_cfg.BufferSize);
            _suppressEvents = false;
        }

        private void ApplyBufferSizeToCombo(int size)
        {
            _cmbBufferSize.SelectedIndex = size < 0 ? 0 : size == 0 ? 1 : _cmbBufferSize.FindStringExact(size.ToString());
            if (_cmbBufferSize.SelectedIndex < 0) _cmbBufferSize.Text = size.ToString();
        }

        private int ReadBufferSizeFromCombo()
        {
            string text = _cmbBufferSize.Text.Trim();
            if (text == _cmbBufferSize.Items[0].ToString() || text.Equals("Min", StringComparison.OrdinalIgnoreCase)) return -1;
            if (text == _cmbBufferSize.Items[1].ToString() || text.Equals("Auto", StringComparison.OrdinalIgnoreCase) || text.Length == 0) return 0;
            int size = ParseLeadingInt(text);
            return size > 0 ? ClampInt(size, 4, 4096) : -1;
        }

        private void ReadUiToConfig()
        {
            _cfg.AutoWatchProcess = _chkAutoWatch.Checked;
            _cfg.DriverName = (_cmbDriver.SelectedIndex <= 0) ? "" : _cmbDriver.SelectedItem.ToString();
            _cfg.SampleRate = ParseLeadingInt(_cmbSampleRate.SelectedItem != null ? _cmbSampleRate.SelectedItem.ToString() : "");
            _cfg.BufferSize = ReadBufferSizeFromCombo();
        }

        private void OnApplyAsioClick(object sender, EventArgs e)
        {
            ReadUiToConfig();
            _ipc.SaveIni(_cfg);
            _ipc.PushConfig(_cfg, _isHookAlive ? SharedIpcClient.CmdReinitAsio : 0u);
            ApplyBufferSizeToCombo(_cfg.BufferSize);
            SetFooter(_isHookAlive ? "已发送设置，正在重新启动 ASIO 音频流。" : "设置已保存，下次连接时生效。");
        }

        private async void OnTestChimeClick(object sender, EventArgs e)
        {
            ReadUiToConfig();
            _ipc.SaveIni(_cfg);

            if (_isAsioRunning)
            {
                _ipc.PushConfig(_cfg, SharedIpcClient.CmdPlayTestTone);
                SetFooter("已请求通过当前游戏音频流播放测试音。");
                return;
            }

            _btnDriverPanel.Enabled = false;
            _btnTestChime.Enabled = false;
            SetFooter("正在通过所选设备播放测试音…");
            string drv = _cfg.DriverName;
            int sr = _cfg.SampleRate;
            int bs = _cfg.BufferSize;

            ProbeResult res = await Task.Run(() => AsioRegistry.RunStandaloneChime(drv, sr, bs));
            if (IsDisposed) return;
            _btnDriverPanel.Enabled = true;
            _btnTestChime.Enabled = true;

            _monitor.ShowProbe(res);
            if (res.Success)
            {
                SetFooter("试音成功，输出设备为 " + res.ActiveDriverName + "。");
            }
            else
            {
                SetFooter("试音失败  " + res.ErrorMsg);
                MessageBox.Show(this, res.ErrorMsg, "ASIO 试音失败", MessageBoxButtons.OK, MessageBoxIcon.Warning);
            }
        }

        private async void OnDriverPanelClick(object sender, EventArgs e)
        {
            ReadUiToConfig();
            if (_isAsioRunning)
            {
                _ipc.SendCommand(SharedIpcClient.CmdOpenControlPanel);
                SetFooter("已请求打开当前驱动面板。");
                return;
            }
            string drv = _cfg.DriverName;
            _btnTestChime.Enabled = false;
            _btnDriverPanel.Enabled = false;
            SetFooter("正在打开驱动面板…");
            bool opened = await Task.Run(() => AsioRegistry.OpenStandaloneControlPanel(drv));
            if (IsDisposed) return;
            _btnTestChime.Enabled = true;
            _btnDriverPanel.Enabled = true;
            SetFooter(opened ? "驱动面板已关闭。" : "未能打开驱动面板，请检查驱动是否可用。");
            QueryCapsAsync();
        }

        private void OnLaunchClick(object sender, EventArgs e)
        {
            ReadUiToConfig();
            _ipc.SaveIni(_cfg);
            _ipc.PushConfig(_cfg);

            uint runningPid = OsuInjector.FindRunningOsuPid();
            if (runningPid != 0)
            {
                if (_isHookAlive)
                {
                    SetFooter("osu! 已连接（PID " + runningPid + "）。");
                    return;
                }
                string err;
                if (OsuInjector.AttachAndInject(runningPid, _hookDllPath, out err))
                {
                    if (_watcher != null) _watcher.MarkPidHandled(runningPid);
                    string p = OsuInjector.GetProcessExePath(runningPid);
                    if (!string.IsNullOrEmpty(p)) { _cfg.OsuExePath = p; _ipc.SaveIni(_cfg); UpdateAutoTargetLabel(); }
                    SetFooter("已连接正在运行的 osu!（PID " + runningPid + "），正在切换音频…");
                }
                else
                {
                    SetFooter("连接失败  " + err);
                    MessageBox.Show(this, err, "连接 osu! 失败",
                        MessageBoxButtons.OK, MessageBoxIcon.Error);
                }
                return;
            }

            // Auto-discover again if not yet found
            if (string.IsNullOrEmpty(_cfg.OsuExePath) || !File.Exists(_cfg.OsuExePath))
            {
                _cfg.OsuExePath = OsuInjector.AutoDiscoverOsuExePath(_binDir, "");
                UpdateAutoTargetLabel();
            }

            if (string.IsNullOrEmpty(_cfg.OsuExePath) || !File.Exists(_cfg.OsuExePath))
            {
                SetFooter("未找到 osu!.exe，请先从游戏快捷方式启动。");
                MessageBox.Show(this, "请先从快捷方式打开 osu!，然后回到此处连接。开启自动连接后，程序会记住游戏路径。",
                    "未找到 osu!stable", MessageBoxButtons.OK, MessageBoxIcon.Information);
                return;
            }

            uint pid;
            string launchErr;
            if (OsuInjector.LaunchAndInject(_cfg.OsuExePath, _hookDllPath, out pid, out launchErr))
            {
                if (_watcher != null) _watcher.MarkPidHandled(pid);
                SetFooter("已启动 osu!stable（PID " + pid + "）。");
            }
            else
            {
                SetFooter("启动失败  " + launchErr);
                MessageBox.Show(this, launchErr, "启动 osu!stable 失败",
                    MessageBoxButtons.OK, MessageBoxIcon.Error);
            }
        }

        private void OnPollTick(object sender, EventArgs e)
        {
            OsuAsioSharedState st = _ipc.ReadState();
            bool alive = false;
            if (st.hookAttached != 0 && st.osuPid != 0)
            {
                try
                {
                    using (var p = Process.GetProcessById((int)st.osuPid))
                    {
                        alive = !p.HasExited;
                    }
                }
                catch { alive = false; }
            }

            bool disconnected = _isHookAlive && !alive;
            bool wasRunning = _isAsioRunning;
            RenderState(st, alive, alive || OsuInjector.FindRunningOsuPid() != 0);
            if (disconnected)
                SetFooter("游戏已断开，可以重新启动 osu!。");
            if (disconnected || (wasRunning && !_isAsioRunning))
                QueryCapsAsync();
        }

        private unsafe void RenderState(OsuAsioSharedState st, bool alive, bool gameOpen)
        {
            bool wasRunning = _isAsioRunning;
            _isHookAlive = alive;
            _isAsioRunning = alive && st.asioRunning != 0;
            if (!wasRunning && _isAsioRunning)
            {
                ++_capsRequest;
                SetCaps(BufferRange(st.minBufferSize, st.maxBufferSize, st.preferredDriverBufSize));
            }
            bool failed = alive && !_isAsioRunning && st.asioErrorCode != 0;
            string status = _isAsioRunning ? "正在输出" : failed ? "设备异常" : alive ? "连接中" : gameOpen ? "等待连接" :
                _cfg.AutoWatchProcess ? "等待游戏" : "手动模式";
            if (_status.Text != status)
            {
                _status.Text = status;
                _status.Invalidate();
            }
            _btnLaunch.Icon = alive ? Symbol.Check : Symbol.Play;
            _btnLaunch.Text = alive ? "osu! 已连接" : gameOpen ? "连接 osu!stable" : "启动 osu!stable";
            _monitor.UpdateState(st, _isAsioRunning);

            string error = alive ? SharedIpcClient.ReadFixedString(st.lastErrorMsg, 256) : "";
            if (!string.IsNullOrEmpty(error) && error != _lastNotice) SetFooter("ASIO 提示  " + error);
            _lastNotice = error;
        }

        private void SetFooter(string msg)
        {
            _lblFooterStatus.Text = msg;
            _tips.SetToolTip(_lblFooterStatus, msg);
        }

        private static void SelectComboByInt(ComboBox cb, int val)
        {
            if (val <= 0) { cb.SelectedIndex = 0; return; }
            for (int i = 1; i < cb.Items.Count; i++)
            {
                if (ParseLeadingInt(cb.Items[i].ToString()) == val)
                {
                    cb.SelectedIndex = i;
                    return;
                }
            }
            cb.SelectedIndex = 0;
        }

        private static int ParseLeadingInt(string s)
        {
            if (string.IsNullOrWhiteSpace(s)) return 0;
            int idx = 0;
            while (idx < s.Length && char.IsDigit(s[idx])) idx++;
            if (idx == 0) return 0;
            int v;
            return int.TryParse(s.Substring(0, idx), out v) ? v : 0;
        }

        private static int ClampInt(int v, int lo, int hi)
        {
            return v < lo ? lo : (v > hi ? hi : v);
        }

        protected override void Dispose(bool disposing)
        {
            if (disposing && !IsDisposed)
            {
                if (_pollTimer != null) _pollTimer.Dispose();
                if (_watcher != null) _watcher.Dispose();
                if (_ipc != null) _ipc.Dispose();
                if (BackgroundImage != null) BackgroundImage.Dispose();
                _tips.Dispose();
            }
            base.Dispose(disposing);
        }
    }
}
