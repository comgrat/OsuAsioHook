using System;
using System.Diagnostics;
using System.Drawing;
using System.Drawing.Drawing2D;
using System.IO;
using System.Threading.Tasks;
using System.Windows.Forms;

namespace OsuAsioControl
{
    public class MainForm : Form
    {
        private readonly SharedIpcClient _ipc;
        private UserConfig _cfg;
        private readonly string _binDir;
        private readonly string _hookDllPath;
        private OsuProcessWatcher _watcher;

        private Image _bannerImg;
        private Image _logoImg;

        private Panel _heroPanel;
        private Label _lblStatusPill;
        private ComboBox _cmbDriver;
        private ComboBox _cmbSampleRate;
        private ComboBox _cmbBufferSize;
        private Label _lblDriverCaps;
        private CheckBox _chkAutoWatch;
        private Label _lblAutoTarget;
        private Button _btnLaunch;
        private Button _btnTestChime;
        private Button _btnDriverPanel;
        private Button _btnApplyAsio;
        private Button _btnRefresh;
        private Button _btnResetXruns;

        private AudioMeterControl _meter;
        private Label _lblTeleDriver;
        private Label _lblTeleLatency;
        private Label _lblTeleEngine;
        private Label _lblTeleMixer;
        private Label _lblFooterStatus;

        private TrackBar _trkMaster;
        private TrackBar _trkMusic;
        private TrackBar _trkSfx;
        private TrackBar _trkOffset;
        private Label _lblMasterVal;
        private Label _lblMusicVal;
        private Label _lblSfxVal;
        private Label _lblOffsetVal;

        private CheckBox _chkAutoLatency;
        private CheckBox _chkSoftLimiter;
        private CheckBox _chkCubicResampler;

        private Timer _pollTimer;
        private bool _suppressEvents;
        private bool _isHookAlive;
        private bool _isAsioRunning;

        // Palette
        private static readonly Color BgWindow = Color.FromArgb(13, 16, 27);
        private static readonly Color BgCard = Color.FromArgb(20, 25, 42);
        private static readonly Color BgInput = Color.FromArgb(28, 34, 56);
        private static readonly Color BorderSubtle = Color.FromArgb(44, 54, 84);
        private static readonly Color AccentPink = Color.FromArgb(255, 102, 170);
        private static readonly Color AccentCyan = Color.FromArgb(56, 189, 248);
        private static readonly Color AccentGreen = Color.FromArgb(52, 211, 153);
        private static readonly Color AccentAmber = Color.FromArgb(251, 191, 36);
        private static readonly Color TextPrimary = Color.FromArgb(241, 245, 255);
        private static readonly Color TextMuted = Color.FromArgb(148, 163, 194);

        public MainForm()
        {
            string asmLoc = typeof(MainForm).Assembly.Location;
            _binDir = !string.IsNullOrEmpty(asmLoc) ? Path.GetDirectoryName(asmLoc) : AppDomain.CurrentDomain.BaseDirectory;
            _hookDllPath = Path.Combine(_binDir, "OsuAsioHook.dll");

            _ipc = new SharedIpcClient(Path.Combine(_binDir, "config.ini"));
            _cfg = _ipc.LoadIni("");
            _cfg.OsuExePath = OsuInjector.AutoDiscoverOsuExePath(_binDir, _cfg.OsuExePath);

            LoadAssets();
            InitWindow();
            BuildLayout();
            PopulateDrivers();
            ApplyConfigToUi();
            _ipc.PushConfig(_cfg);

            // Start 25ms background Auto-Hook watcher for osu!.exe (zero manual path entry!)
            _watcher = new OsuProcessWatcher(
                _hookDllPath,
                () => _cfg.AutoWatchProcess,
                OnAutoInjected);
            _watcher.Start();

            _pollTimer = new Timer();
            _pollTimer.Interval = 33;
            _pollTimer.Tick += OnPollTick;
            _pollTimer.Start();

            // Query hardware buffer caps asynchronously when idle
            QueryCapsAsync();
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
                        SetFooter("Auto-Hook: Captured osu!.exe (PID " + pid + ") and injected ASIO engine!");
                    }
                    else
                    {
                        SetFooter("Auto-Hook detected osu!.exe (PID " + pid + ") but inject failed: " + err);
                    }
                }));
            }
            catch { }
        }

        private void LoadAssets()
        {
            string[] searchRoots = new[]
            {
                Path.Combine(_binDir, "assets"),
                Path.GetFullPath(Path.Combine(_binDir, @"..\assets"))
            };
            foreach (string root in searchRoots)
            {
                string banner = Path.Combine(root, "hero_banner.png");
                string logo = Path.Combine(root, "app_logo.png");
                string ico = Path.Combine(root, "app_logo.ico");
                if (_bannerImg == null && File.Exists(banner))
                {
                    try { _bannerImg = Image.FromFile(banner); } catch { }
                }
                if (_logoImg == null && File.Exists(logo))
                {
                    try { _logoImg = Image.FromFile(logo); } catch { }
                }
                if (File.Exists(ico))
                {
                    try { Icon = new Icon(ico); } catch { }
                }
            }
        }

        private void InitWindow()
        {
            Text = "osu! ASIO Bridge — Standalone Low-Latency Audio Engine";
            ClientSize = new Size(920, 646);
            MinimumSize = new Size(880, 616);
            FormBorderStyle = FormBorderStyle.FixedSingle;
            MaximizeBox = false;
            StartPosition = FormStartPosition.CenterScreen;
            BackColor = BgWindow;
            ForeColor = TextPrimary;
            Font = new Font("Segoe UI", 9.5f);
            DoubleBuffered = true;
        }

        private void BuildLayout()
        {
            // 1. Hero Header Banner
            _heroPanel = new Panel
            {
                Location = new Point(0, 0),
                Size = new Size(ClientSize.Width, 126),
                BackColor = BgWindow
            };
            _heroPanel.Paint += PaintHeroBanner;
            Controls.Add(_heroPanel);

            _lblStatusPill = new Label
            {
                Text = "● WATCHING",
                AutoSize = false,
                Size = new Size(176, 28),
                Location = new Point(ClientSize.Width - 196, 22),
                TextAlign = ContentAlignment.MiddleCenter,
                Font = new Font("Segoe UI Semibold", 8.8f),
                ForeColor = AccentCyan,
                BackColor = Color.FromArgb(24, 32, 54),
                UseMnemonic = false
            };
            _lblStatusPill.Paint += (s, e) =>
            {
                using (var pen = new Pen(Color.FromArgb(90, _lblStatusPill.ForeColor), 1.2f))
                {
                    e.Graphics.DrawRectangle(pen, 0, 0, _lblStatusPill.Width - 1, _lblStatusPill.Height - 1);
                }
            };
            _heroPanel.Controls.Add(_lblStatusPill);

            // 2. Left Card: ASIO Driver & Auto-Hook Control
            Panel leftCard = CreateCard(18, 140, 424, 460);
            Controls.Add(leftCard);
            AddSectionHeader(leftCard, "ASIO DRIVER & ULTRA-LOW BUFFER", AccentPink, 16, 14);

            AddFieldLabel(leftCard, "ASIO Audio Device (32-bit Native COM)", 16, 44);
            _cmbDriver = CreateComboBox(16, 65, 322, false);
            _cmbDriver.SelectedIndexChanged += (s, e) =>
            {
                if (_suppressEvents) return;
                ReadUiToConfig();
                _ipc.SaveIni(_cfg);
                QueryCapsAsync();
            };
            leftCard.Controls.Add(_cmbDriver);

            _btnRefresh = CreateSecondaryButton("Refresh", 346, 64, 62, 28);
            _btnRefresh.Click += (s, e) => { PopulateDrivers(); QueryCapsAsync(); };
            leftCard.Controls.Add(_btnRefresh);

            AddFieldLabel(leftCard, "Sample Rate", 16, 102);
            _cmbSampleRate = CreateComboBox(16, 123, 186, false);
            _cmbSampleRate.Items.AddRange(new object[]
            {
                "Auto (Driver Default)",
                "44100 Hz", "48000 Hz", "88200 Hz", "96000 Hz",
                "176400 Hz", "192000 Hz", "352800 Hz", "384000 Hz"
            });
            leftCard.Controls.Add(_cmbSampleRate);

            AddFieldLabel(leftCard, "Buffer Size (Samples / 可手动输入)", 216, 102);
            _cmbBufferSize = CreateComboBox(216, 123, 192, true);
            _cmbBufferSize.Items.AddRange(new object[]
            {
                "Min (Hardware Lowest)",
                "Auto (Driver Preferred)",
                "8", "16", "24", "32", "48", "64", "96", "128", "192", "256", "512"
            });
            leftCard.Controls.Add(_cmbBufferSize);

            _lblDriverCaps = new Label
            {
                Text = "HW Caps: Probing selected ASIO driver...",
                Location = new Point(16, 155),
                Size = new Size(392, 18),
                ForeColor = AccentCyan,
                Font = new Font("Consolas", 7.9f),
                UseMnemonic = false
            };
            leftCard.Controls.Add(_lblDriverCaps);

            _btnApplyAsio = CreateSecondaryButton("Apply / Hot-Restart ASIO", 16, 180, 192, 34);
            _btnApplyAsio.Click += OnApplyAsioClick;
            leftCard.Controls.Add(_btnApplyAsio);

            _btnDriverPanel = CreateSecondaryButton("Driver Control Panel", 216, 180, 192, 34);
            _btnDriverPanel.Click += OnDriverPanelClick;
            leftCard.Controls.Add(_btnDriverPanel);

            _btnTestChime = CreateAccentOutlineButton("Test ASIO Chime / 试音检测", 16, 222, 392, 34, AccentCyan);
            _btnTestChime.Click += OnTestChimeClick;
            leftCard.Controls.Add(_btnTestChime);

            // Auto-Process Watcher Zone (No manual path input needed!)
            Panel watchBox = new Panel
            {
                Location = new Point(16, 268),
                Size = new Size(392, 76),
                BackColor = Color.FromArgb(16, 21, 36)
            };
            watchBox.Paint += (s, e) =>
            {
                using (var pen = new Pen(Color.FromArgb(55, AccentCyan), 1f))
                {
                    e.Graphics.DrawRectangle(pen, 0, 0, watchBox.Width - 1, watchBox.Height - 1);
                }
            };
            leftCard.Controls.Add(watchBox);

            _chkAutoWatch = new CheckBox
            {
                Text = "Auto-Hook osu!.exe 进程监听（免填路径）",
                Location = new Point(10, 8),
                AutoSize = true,
                Checked = true,
                ForeColor = AccentGreen,
                Font = new Font("Segoe UI Semibold", 8.8f),
                UseMnemonic = false
            };
            _chkAutoWatch.CheckedChanged += (s, e) =>
            {
                if (_suppressEvents) return;
                _cfg.AutoWatchProcess = _chkAutoWatch.Checked;
                _ipc.SaveIni(_cfg);
                SetFooter(_cfg.AutoWatchProcess
                    ? "Auto-Hook active: just launch osu! normally from desktop/taskbar."
                    : "Auto-Hook paused: use the button below to launch or attach manually.");
            };
            watchBox.Controls.Add(_chkAutoWatch);

            var lblWatchDesc = new Label
            {
                Text = "平时怎么开游戏就怎么开，自动捕获挂载并接管全音频（音乐+音效）。",
                Location = new Point(10, 31),
                Size = new Size(372, 17),
                ForeColor = TextMuted,
                Font = new Font("Segoe UI", 7.8f),
                UseMnemonic = false
            };
            watchBox.Controls.Add(lblWatchDesc);

            _lblAutoTarget = new Label
            {
                Text = "Auto-Detected: scanning...",
                Location = new Point(10, 51),
                Size = new Size(372, 18),
                ForeColor = TextPrimary,
                Font = new Font("Consolas", 7.8f),
                AutoEllipsis = true,
                UseMnemonic = false
            };
            watchBox.Controls.Add(_lblAutoTarget);

            _btnLaunch = new Button
            {
                Text = "QUICK  LAUNCH  osu!stable  (ASIO)",
                Location = new Point(16, 356),
                Size = new Size(392, 46),
                FlatStyle = FlatStyle.Flat,
                ForeColor = Color.White,
                Font = new Font("Segoe UI", 10.2f, FontStyle.Bold),
                Cursor = Cursors.Hand
            };
            _btnLaunch.FlatAppearance.BorderSize = 0;
            _btnLaunch.Paint += PaintLaunchButton;
            _btnLaunch.Click += OnLaunchClick;
            leftCard.Controls.Add(_btnLaunch);

            var lblHint = new Label
            {
                Text = "BGM + Hitsounds + Slider + Spinner 全部走单路原生 ASIO，零磁盘文件修改。\r\n已运行的 osu! 挂载后会在 1 秒内自动无感从 WASAPI 迁移到 ASIO。",
                Location = new Point(16, 410),
                Size = new Size(392, 40),
                ForeColor = TextMuted,
                Font = new Font("Segoe UI", 7.9f),
                UseMnemonic = false
            };
            leftCard.Controls.Add(lblHint);

            // 3. Right Top Card: Live Meters & Telemetry
            Panel teleCard = CreateCard(458, 140, 444, 220);
            Controls.Add(teleCard);
            AddSectionHeader(teleCard, "LIVE TELEMETRY & OUTPUT METERS", AccentCyan, 16, 14);

            _btnResetXruns = CreateSecondaryButton("Reset XRuns", 342, 10, 86, 24);
            _btnResetXruns.Font = new Font("Segoe UI", 7.8f);
            _btnResetXruns.Click += (s, e) => _ipc.SendCommand(SharedIpcClient.CmdResetXruns);
            teleCard.Controls.Add(_btnResetXruns);

            _meter = new AudioMeterControl
            {
                Location = new Point(16, 40),
                Size = new Size(412, 92)
            };
            teleCard.Controls.Add(_meter);

            _lblTeleDriver = CreateTeleLabel(teleCard, "Driver: Waiting for osu! or standalone test...", 16, 140);
            _lblTeleLatency = CreateTeleLabel(teleCard, "Buffer / Latency: —", 16, 159);
            _lblTeleEngine = CreateTeleLabel(teleCard, "Engine: —", 16, 178);
            _lblTeleMixer = CreateTeleLabel(teleCard, "Mixer: —", 16, 197);

            // 4. Right Bottom Card: Real-Time Zero-Bug Mixer & Sync Tuning
            Panel mixCard = CreateCard(458, 372, 444, 228);
            Controls.Add(mixCard);
            AddSectionHeader(mixCard, "REAL-TIME MIXER & CLOCK SYNC (HOT-APPLY)", AccentPink, 16, 12);

            BuildSliderRow(mixCard, "Master Gain", 40, 0, 150, 100, out _trkMaster, out _lblMasterVal);
            BuildSliderRow(mixCard, "Music Trim", 68, 0, 150, 100, out _trkMusic, out _lblMusicVal);
            BuildSliderRow(mixCard, "Hitsound Trim", 96, 0, 150, 100, out _trkSfx, out _lblSfxVal);
            BuildSliderRow(mixCard, "Clock Offset", 124, -300, 300, 0, out _trkOffset, out _lblOffsetVal);

            _chkAutoLatency = CreateCheckBox(mixCard, "Auto-Compensate ASIO Output Latency (Recommended)", 16, 156, true);
            _chkSoftLimiter = CreateCheckBox(mixCard, "Transparent Soft-Limiter (Anti-Clip on Stacked Hitsounds)", 16, 179, true);
            _chkCubicResampler = CreateCheckBox(mixCard, "4-Pt Cubic Hermite Resampler (Nightcore / Spinner / 48k+)", 16, 202, true);

            // 5. Footer Status Bar
            _lblFooterStatus = new Label
            {
                Text = "Auto-Hook ready. Launch osu! normally from desktop/taskbar or click Quick Launch.",
                Location = new Point(18, 610),
                Size = new Size(884, 24),
                ForeColor = TextMuted,
                Font = new Font("Segoe UI", 8.5f),
                TextAlign = ContentAlignment.MiddleLeft,
                UseMnemonic = false
            };
            Controls.Add(_lblFooterStatus);
        }

        private void PaintHeroBanner(object sender, PaintEventArgs e)
        {
            var g = e.Graphics;
            g.SmoothingMode = SmoothingMode.AntiAlias;
            g.TextRenderingHint = System.Drawing.Text.TextRenderingHint.ClearTypeGridFit;

            if (_bannerImg != null)
            {
                g.DrawImage(_bannerImg, new Rectangle(0, 0, _heroPanel.Width, _heroPanel.Height));
            }
            else
            {
                using (var br = new LinearGradientBrush(new Rectangle(0, 0, _heroPanel.Width, _heroPanel.Height),
                    Color.FromArgb(14, 18, 34), Color.FromArgb(26, 22, 48), 15f))
                {
                    g.FillRectangle(br, 0, 0, _heroPanel.Width, _heroPanel.Height);
                }
            }

            if (_logoImg != null)
            {
                g.InterpolationMode = InterpolationMode.HighQualityBicubic;
                g.DrawImage(_logoImg, new Rectangle(22, 20, 84, 84));
            }

            using (var titleFont = new Font("Segoe UI", 20f, FontStyle.Bold))
            using (var subFont = new Font("Segoe UI", 9.5f))
            using (var tagFont = new Font("Consolas", 8.2f))
            using (var whiteBrush = new SolidBrush(Color.White))
            using (var pinkBrush = new SolidBrush(AccentPink))
            using (var mutedBrush = new SolidBrush(Color.FromArgb(192, 205, 232)))
            {
                g.DrawString("osu!", titleFont, pinkBrush, 120, 24);
                g.DrawString("ASIO Bridge", titleFont, whiteBrush, 184, 24);
                g.DrawString("Standalone Full-Audio ASIO Engine for osu!stable (BGM + All SFX)", subFont, mutedBrush, 122, 64);
                g.DrawString("NATIVE COM IASIO  •  8-SMP ULTRA-LOW BUF  •  AUTO-HOOK  •  QPC SYNC", tagFont, new SolidBrush(AccentCyan), 122, 87);
            }

            using (var sep = new Pen(Color.FromArgb(65, 255, 102, 170), 1f))
            {
                g.DrawLine(sep, 0, _heroPanel.Height - 1, _heroPanel.Width, _heroPanel.Height - 1);
            }
        }

        private void PaintLaunchButton(object sender, PaintEventArgs e)
        {
            var btn = (Button)sender;
            var g = e.Graphics;
            g.SmoothingMode = SmoothingMode.AntiAlias;
            var r = new Rectangle(0, 0, btn.Width, btn.Height);

            Color c1 = _isHookAlive ? Color.FromArgb(16, 185, 129) : Color.FromArgb(236, 72, 153);
            Color c2 = _isHookAlive ? Color.FromArgb(14, 165, 233) : Color.FromArgb(139, 92, 246);
            using (var grad = new LinearGradientBrush(r, c1, c2, 0f))
            {
                g.FillRectangle(grad, r);
            }
            TextRenderer.DrawText(g, btn.Text, btn.Font, r, Color.White,
                TextFormatFlags.HorizontalCenter | TextFormatFlags.VerticalCenter);
        }

        private Panel CreateCard(int x, int y, int w, int h)
        {
            var p = new Panel
            {
                Location = new Point(x, y),
                Size = new Size(w, h),
                BackColor = BgCard
            };
            p.Paint += (s, e) =>
            {
                using (var pen = new Pen(BorderSubtle, 1f))
                {
                    e.Graphics.DrawRectangle(pen, 0, 0, p.Width - 1, p.Height - 1);
                }
            };
            return p;
        }

        private void AddSectionHeader(Control parent, string title, Color accent, int x, int y)
        {
            var bar = new Panel { Location = new Point(x, y + 2), Size = new Size(4, 14), BackColor = accent };
            var lbl = new Label
            {
                Text = title,
                Location = new Point(x + 10, y),
                AutoSize = true,
                ForeColor = TextPrimary,
                Font = new Font("Segoe UI Semibold", 9.0f),
                UseMnemonic = false
            };
            parent.Controls.Add(bar);
            parent.Controls.Add(lbl);
        }

        private void AddFieldLabel(Control parent, string text, int x, int y)
        {
            parent.Controls.Add(new Label
            {
                Text = text,
                Location = new Point(x, y),
                AutoSize = true,
                ForeColor = TextMuted,
                Font = new Font("Segoe UI", 8.3f),
                UseMnemonic = false
            });
        }

        private Label CreateTeleLabel(Control parent, string text, int x, int y)
        {
            var l = new Label
            {
                Text = text,
                Location = new Point(x, y),
                Size = new Size(412, 17),
                ForeColor = TextPrimary,
                Font = new Font("Consolas", 8.2f),
                UseMnemonic = false
            };
            parent.Controls.Add(l);
            return l;
        }

        private ComboBox CreateComboBox(int x, int y, int w, bool editable)
        {
            var cb = new ComboBox
            {
                Location = new Point(x, y),
                Size = new Size(w, 26),
                DropDownStyle = editable ? ComboBoxStyle.DropDown : ComboBoxStyle.DropDownList,
                DrawMode = DrawMode.OwnerDrawFixed,
                ItemHeight = 20,
                BackColor = BgInput,
                ForeColor = TextPrimary,
                FlatStyle = FlatStyle.Flat
            };
            cb.DrawItem += (s, e) =>
            {
                if (e.Index < 0) return;
                bool sel = (e.State & DrawItemState.Selected) != 0 && (e.State & DrawItemState.ComboBoxEdit) == 0;
                Color bg = sel ? Color.FromArgb(52, 64, 102) : BgInput;
                using (var br = new SolidBrush(bg)) e.Graphics.FillRectangle(br, e.Bounds);
                string txt = cb.Items[e.Index].ToString();
                TextRenderer.DrawText(e.Graphics, txt, cb.Font,
                    new Rectangle(e.Bounds.X + 4, e.Bounds.Y, e.Bounds.Width - 6, e.Bounds.Height),
                    TextPrimary, TextFormatFlags.VerticalCenter | TextFormatFlags.Left | TextFormatFlags.EndEllipsis);
            };
            return cb;
        }

        private Button CreateSecondaryButton(string text, int x, int y, int w, int h)
        {
            var b = new Button
            {
                Text = text,
                Location = new Point(x, y),
                Size = new Size(w, h),
                FlatStyle = FlatStyle.Flat,
                BackColor = BgInput,
                ForeColor = TextPrimary,
                Font = new Font("Segoe UI Semibold", 8.6f),
                Cursor = Cursors.Hand
            };
            b.FlatAppearance.BorderColor = BorderSubtle;
            b.FlatAppearance.BorderSize = 1;
            b.FlatAppearance.MouseOverBackColor = Color.FromArgb(40, 48, 78);
            return b;
        }

        private Button CreateAccentOutlineButton(string text, int x, int y, int w, int h, Color accent)
        {
            var b = CreateSecondaryButton(text, x, y, w, h);
            b.ForeColor = accent;
            b.FlatAppearance.BorderColor = Color.FromArgb(140, accent);
            return b;
        }

        private void BuildSliderRow(Control parent, string label, int y, int min, int max, int val,
            out TrackBar trk, out Label valLbl)
        {
            parent.Controls.Add(new Label
            {
                Text = label,
                Location = new Point(16, y + 3),
                Size = new Size(92, 20),
                ForeColor = TextMuted,
                Font = new Font("Segoe UI", 8.6f),
                UseMnemonic = false
            });

            trk = new TrackBar
            {
                Location = new Point(110, y - 2),
                Size = new Size(254, 28),
                Minimum = min,
                Maximum = max,
                Value = val,
                TickStyle = TickStyle.None,
                BackColor = BgCard
            };
            trk.Scroll += OnLiveMixerChanged;
            parent.Controls.Add(trk);

            valLbl = new Label
            {
                Location = new Point(368, y + 3),
                Size = new Size(64, 20),
                ForeColor = TextPrimary,
                Font = new Font("Consolas", 8.6f),
                TextAlign = ContentAlignment.MiddleRight
            };
            parent.Controls.Add(valLbl);
        }

        private CheckBox CreateCheckBox(Control parent, string text, int x, int y, bool check)
        {
            var cb = new CheckBox
            {
                Text = text,
                Location = new Point(x, y),
                AutoSize = true,
                Checked = check,
                ForeColor = TextPrimary,
                Font = new Font("Segoe UI", 8.3f),
                UseMnemonic = false
            };
            cb.CheckedChanged += OnLiveMixerChanged;
            parent.Controls.Add(cb);
            return cb;
        }

        private void PopulateDrivers()
        {
            _suppressEvents = true;
            string prev = (_cmbDriver.SelectedItem != null) ? _cmbDriver.SelectedItem.ToString() : _cfg.DriverName;
            _cmbDriver.Items.Clear();
            _cmbDriver.Items.Add("Auto (Prefer External USB DAC)");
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
            if (_isAsioRunning) return; // Don't disturb exclusive ASIO while osu! is streaming
            string drv = (_cmbDriver.SelectedIndex <= 0) ? "" : _cmbDriver.SelectedItem.ToString();
            _lblDriverCaps.Text = "HW Caps: Querying ASIO driver capabilities...";
            DriverCapsResult caps = await Task.Run(() => AsioRegistry.QueryDriverCaps(drv));
            if (IsDisposed) return;

            if (caps.Valid)
            {
                double minMs = (caps.SampleRate > 0) ? (caps.MinBuf / caps.SampleRate * 1000.0) : 0;
                if (caps.MinBuf == caps.MaxBuf)
                {
                    _lblDriverCaps.Text = string.Format("HW Caps: Fixed {0} smp ({1:0.00}ms) @ {2}Hz — tune in Driver Panel",
                        caps.MinBuf, minMs, (int)Math.Round(caps.SampleRate));
                }
                else
                {
                    _lblDriverCaps.Text = string.Format("HW Caps: {0}..{1} smp (min {2:0.00}ms, pref {3}, gran {4}) • {5}Hz",
                        caps.MinBuf, caps.MaxBuf, minMs, caps.PrefBuf, caps.Granularity, (int)Math.Round(caps.SampleRate));
                }
            }
            else
            {
                _lblDriverCaps.Text = "HW Caps: " + (string.IsNullOrEmpty(caps.ErrorMsg) ? "Driver unavailable / unplugged" : caps.ErrorMsg);
            }
        }

        private void UpdateAutoTargetLabel()
        {
            if (!string.IsNullOrEmpty(_cfg.OsuExePath) && File.Exists(_cfg.OsuExePath))
            {
                _lblAutoTarget.Text = "Auto-Detected: " + _cfg.OsuExePath;
            }
            else
            {
                _lblAutoTarget.Text = "Target: Waiting for osu!.exe process launch...";
            }
        }

        private void ApplyConfigToUi()
        {
            _suppressEvents = true;
            _chkAutoWatch.Checked = _cfg.AutoWatchProcess;
            UpdateAutoTargetLabel();

            SelectComboByInt(_cmbSampleRate, _cfg.SampleRate);
            ApplyBufferSizeToCombo(_cfg.BufferSize);

            _trkMaster.Value = ClampInt((int)Math.Round(_cfg.MasterVolume * 100f), 0, 150);
            _trkMusic.Value = ClampInt((int)Math.Round(_cfg.MusicVolumeTrim * 100f), 0, 150);
            _trkSfx.Value = ClampInt((int)Math.Round(_cfg.HitsoundVolumeTrim * 100f), 0, 150);
            _trkOffset.Value = ClampInt((int)Math.Round(_cfg.LatencyCompensationMs * 10f), -300, 300);

            _chkAutoLatency.Checked = _cfg.AutoCompensateLatency;
            _chkSoftLimiter.Checked = _cfg.EnableSoftLimiter;
            _chkCubicResampler.Checked = _cfg.ResamplerQuality >= 1;

            UpdateSliderLabels();
            _suppressEvents = false;
        }

        private void ApplyBufferSizeToCombo(int bufSize)
        {
            if (bufSize < 0)
            {
                _cmbBufferSize.SelectedIndex = 0; // Min (Hardware Lowest)
                return;
            }
            if (bufSize == 0)
            {
                _cmbBufferSize.SelectedIndex = 1; // Auto (Driver Preferred)
                return;
            }
            string s = bufSize.ToString();
            for (int i = 2; i < _cmbBufferSize.Items.Count; i++)
            {
                if (_cmbBufferSize.Items[i].ToString() == s)
                {
                    _cmbBufferSize.SelectedIndex = i;
                    return;
                }
            }
            _cmbBufferSize.Text = s;
        }

        private int ReadBufferSizeFromCombo()
        {
            string txt = (_cmbBufferSize.Text ?? "").Trim();
            if (txt.StartsWith("Min", StringComparison.OrdinalIgnoreCase)) return -1;
            if (txt.StartsWith("Auto", StringComparison.OrdinalIgnoreCase) || string.IsNullOrEmpty(txt)) return 0;
            int v = ParseLeadingInt(txt);
            if (v > 0) return Math.Max(4, Math.Min(4096, v));
            return -1;
        }

        private void ReadUiToConfig()
        {
            _cfg.AutoWatchProcess = _chkAutoWatch.Checked;
            _cfg.DriverName = (_cmbDriver.SelectedIndex <= 0) ? "" : _cmbDriver.SelectedItem.ToString();
            _cfg.SampleRate = ParseLeadingInt(_cmbSampleRate.SelectedItem != null ? _cmbSampleRate.SelectedItem.ToString() : "");
            _cfg.BufferSize = ReadBufferSizeFromCombo();
            _cfg.MasterVolume = _trkMaster.Value / 100f;
            _cfg.MusicVolumeTrim = _trkMusic.Value / 100f;
            _cfg.HitsoundVolumeTrim = _trkSfx.Value / 100f;
            _cfg.LatencyCompensationMs = _trkOffset.Value / 10f;
            _cfg.AutoCompensateLatency = _chkAutoLatency.Checked;
            _cfg.EnableSoftLimiter = _chkSoftLimiter.Checked;
            _cfg.ResamplerQuality = _chkCubicResampler.Checked ? 1 : 0;
        }

        private void UpdateSliderLabels()
        {
            _lblMasterVal.Text = _trkMaster.Value + "%";
            _lblMusicVal.Text = _trkMusic.Value + "%";
            _lblSfxVal.Text = _trkSfx.Value + "%";
            float ms = _trkOffset.Value / 10f;
            _lblOffsetVal.Text = (ms >= 0 ? "+" : "") + ms.ToString("0.0") + "ms";
        }

        private void OnLiveMixerChanged(object sender, EventArgs e)
        {
            if (_suppressEvents) return;
            UpdateSliderLabels();
            ReadUiToConfig();
            _ipc.PushConfig(_cfg);
            _ipc.SaveIni(_cfg);
        }

        private void OnApplyAsioClick(object sender, EventArgs e)
        {
            ReadUiToConfig();
            _ipc.SaveIni(_cfg);
            _ipc.PushConfig(_cfg, SharedIpcClient.CmdReinitAsio);
            SetFooter(_isHookAlive
                ? "Applied live ASIO hot-restart (buffer=" + (_cfg.BufferSize < 0 ? "HW Min" : (_cfg.BufferSize == 0 ? "Preferred" : _cfg.BufferSize + " smp")) + ")."
                : "Configuration saved. Launch osu! normally or click Quick Launch.");
        }

        private async void OnTestChimeClick(object sender, EventArgs e)
        {
            ReadUiToConfig();
            _ipc.SaveIni(_cfg);

            if (_isHookAlive && _isAsioRunning)
            {
                _ipc.PushConfig(_cfg, SharedIpcClient.CmdPlayTestTone);
                SetFooter("Played test chime through active osu! ASIO stream.");
                return;
            }

            _btnDriverPanel.Enabled = false;
            _btnTestChime.Enabled = false;
            SetFooter("Probing ASIO driver & playing test chime...");
            string drv = _cfg.DriverName;
            int sr = _cfg.SampleRate;
            int bs = _cfg.BufferSize;

            ProbeResult res = await Task.Run(() => AsioRegistry.RunStandaloneChime(drv, sr, bs));
            if (IsDisposed) return;
            _btnDriverPanel.Enabled = true;
            _btnTestChime.Enabled = true;

            if (res.Success)
            {
                double bufMs = (res.SampleRate > 0) ? (res.BufferSize / res.SampleRate * 1000.0) : 0;
                double latMs = (res.SampleRate > 0) ? (res.LatencySamples / res.SampleRate * 1000.0) : 0;
                _lblTeleDriver.Text = string.Format("Driver: {0} ({1} Hz, {2})", res.ActiveDriverName, (int)res.SampleRate, AsioRegistry.FormatSampleType(res.SampleType));
                _lblTeleLatency.Text = string.Format("Buffer: {0} smp ({1:0.00} ms)  |  Out Lat: {2} smp ({3:0.00} ms)", res.BufferSize, bufMs, res.LatencySamples, latMs);
                SetFooter("ASIO test chime succeeded on " + res.ActiveDriverName + " (" + res.BufferSize + " smp / " + bufMs.ToString("0.00") + " ms)!");
            }
            else
            {
                SetFooter("ASIO test failed: " + res.ErrorMsg);
                MessageBox.Show("ASIO driver test failed:\n\n" + res.ErrorMsg, "ASIO Probe Error",
                    MessageBoxButtons.OK, MessageBoxIcon.Warning);
            }
        }

        private async void OnDriverPanelClick(object sender, EventArgs e)
        {
            ReadUiToConfig();
            if (_isHookAlive)
            {
                _ipc.SendCommand(SharedIpcClient.CmdOpenControlPanel);
                SetFooter("Requested ASIO Driver Control Panel from active hook.");
                return;
            }
            string drv = _cfg.DriverName;
            _btnTestChime.Enabled = false;
            _btnDriverPanel.Enabled = false;
            SetFooter("Opening standalone ASIO driver control panel...");
            bool opened = await Task.Run(() => AsioRegistry.OpenStandaloneControlPanel(drv));
            if (IsDisposed) return;
            _btnTestChime.Enabled = true;
            _btnDriverPanel.Enabled = true;
            SetFooter(opened ? "ASIO driver control panel closed." : "Could not open the ASIO driver control panel.");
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
                    SetFooter("osu!.exe (PID " + runningPid + ") is already hooked and running with ASIO.");
                    return;
                }
                string err;
                if (OsuInjector.AttachAndInject(runningPid, _hookDllPath, out err))
                {
                    if (_watcher != null) _watcher.MarkPidHandled(runningPid);
                    string p = OsuInjector.GetProcessExePath(runningPid);
                    if (!string.IsNullOrEmpty(p)) { _cfg.OsuExePath = p; _ipc.SaveIni(_cfg); UpdateAutoTargetLabel(); }
                    SetFooter("Injected into running osu!.exe (PID " + runningPid + ") — auto-migrating audio to ASIO...");
                }
                else
                {
                    SetFooter("Attach failed: " + err);
                    MessageBox.Show("Failed to attach to osu!.exe:\n\n" + err, "Attach Failed",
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
                SetFooter("No osu!.exe found automatically — just open osu! from your shortcut and Auto-Hook will catch it!");
                MessageBox.Show(
                    "osu!.exe was not found in the registry or default folders yet.\n\n" +
                    "You don't need to enter a path: simply start osu! normally from your desktop/taskbar shortcut while Auto-Hook is enabled, and this tool will automatically capture it and remember its location.",
                    "Auto-Hook Ready", MessageBoxButtons.OK, MessageBoxIcon.Information);
                return;
            }

            uint pid;
            string launchErr;
            if (OsuInjector.LaunchAndInject(_cfg.OsuExePath, _hookDllPath, out pid, out launchErr))
            {
                if (_watcher != null) _watcher.MarkPidHandled(pid);
                SetFooter("Launched osu!stable (PID " + pid + ") with OsuAsioHook.dll injected prior to BASS_Init!");
            }
            else
            {
                SetFooter("Launch failed: " + launchErr);
                MessageBox.Show("Failed to launch osu!stable with ASIO:\n\n" + launchErr, "Launch Failed",
                    MessageBoxButtons.OK, MessageBoxIcon.Error);
            }
        }

        private unsafe void OnPollTick(object sender, EventArgs e)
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

            _isHookAlive = alive;
            _isAsioRunning = alive && st.asioRunning != 0;

            if (_isAsioRunning)
            {
                _lblStatusPill.Text = "● ASIO STREAMING";
                _lblStatusPill.ForeColor = AccentGreen;
                _btnLaunch.Text = "osu!stable  RUNNING  (ASIO ACTIVE)";
            }
            else if (_isHookAlive)
            {
                _lblStatusPill.Text = "● HOOKED (SYNCING)";
                _lblStatusPill.ForeColor = AccentAmber;
                _btnLaunch.Text = "osu!stable  HOOKED  (PID " + st.osuPid + ")";
            }
            else
            {
                uint runningPid = OsuInjector.FindRunningOsuPid();
                _lblStatusPill.Text = _cfg.AutoWatchProcess ? "● AUTO-WATCHING" : "● STANDBY";
                _lblStatusPill.ForeColor = _cfg.AutoWatchProcess ? AccentCyan : TextMuted;
                _btnLaunch.Text = (runningPid != 0)
                    ? "ATTACH  TO  RUNNING  osu!.exe  (PID " + runningPid + ")"
                    : "QUICK  LAUNCH  osu!stable  (ASIO)";
            }
            _btnLaunch.Invalidate();

            if (alive)
            {
                _meter.SetLevels(st.peakL, st.peakR, st.musicPeakL, st.musicPeakR, st.sfxPeakL, st.sfxPeakR);

                string drv = SharedIpcClient.ReadFixedString(st.activeDriverName, 128);
                string err = SharedIpcClient.ReadFixedString(st.lastErrorMsg, 256);
                double sr = st.sampleRate > 0 ? st.sampleRate : 44100.0;
                double bufMs = st.bufferSize / sr * 1000.0;
                double outMs = st.outputLatencySamples / sr * 1000.0;

                _lblTeleDriver.Text = string.Format("Driver: {0}  •  {1} Hz  •  {2}",
                    string.IsNullOrEmpty(drv) ? "(migrating to ASIO...)" : drv,
                    (int)Math.Round(sr),
                    AsioRegistry.FormatSampleType(st.sampleType));
                _lblTeleLatency.Text = string.Format("Buffer: {0} smp ({1:0.00} ms)  |  Out Lat: {2} smp ({3:0.00} ms)",
                    st.bufferSize, bufMs, st.outputLatencySamples, outMs);
                _lblTeleEngine.Text = string.Format("CPU: {0:0.0}%  |  XRuns: {1}  |  Hooks: BASS {2} / FX {3}",
                    st.cpuLoadPercent, st.xrunCount, st.hookedBassCount, st.hookedBassFxCount);

                string musicInfo = st.musicPlaying != 0
                    ? string.Format("{0:0.0}s/{1:0.0}s ({2:0.00}x @ {3}Hz)",
                        st.musicPositionMs / 1000.0, st.musicLengthMs / 1000.0,
                        st.musicRateRatio, (int)Math.Round(st.musicEffectiveFreq))
                    : "Idle";
                _lblTeleMixer.Text = string.Format("Voices: {0}  |  Samples: {1}  |  BGM: {2}",
                    st.activeSampleVoices, st.loadedSampleCount, musicInfo);

                if (!string.IsNullOrEmpty(err))
                {
                    SetFooter("ASIO Notice: " + err);
                }
            }
            else
            {
                _meter.SetLevels(0, 0, 0, 0, 0, 0);
            }
        }

        private void SetFooter(string msg)
        {
            if (_lblFooterStatus != null && _lblFooterStatus.Text != msg)
            {
                _lblFooterStatus.Text = msg;
            }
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

        protected override void OnFormClosed(FormClosedEventArgs e)
        {
            if (_pollTimer != null) _pollTimer.Stop();
            if (_watcher != null) _watcher.Dispose();
            if (_ipc != null) _ipc.Dispose();
            if (_bannerImg != null) _bannerImg.Dispose();
            if (_logoImg != null) _logoImg.Dispose();
            base.OnFormClosed(e);
        }
    }
}
