using System;
using System.Drawing;
using System.Drawing.Drawing2D;
using System.Windows.Forms;

namespace OsuAsioControl
{
    public partial class MainForm
    {
        private Theme _ui;
        private readonly ToolTip _tips = new ToolTip { InitialDelay = 450, AutoPopDelay = 12000 };
        private Control _status;
        private ComboBox _cmbDriver, _cmbSampleRate, _cmbBufferSize;
        private Label _lblAutoTarget, _lblMusicRoute, _lblFooterStatus;
        private Toggle _chkAutoWatch, _chkNativeMusic;
        private ActionButton _btnTheme, _btnLaunch, _btnTestChime, _btnDriverPanel;

        private void InitWindow(float scale)
        {
            _ui = new Theme(scale);
            AutoScaleMode = AutoScaleMode.None;
            Text = "osu! ASIO Bridge";
            FormBorderStyle = FormBorderStyle.None;
            MaximizeBox = false;
            ClientSize = new Size(_ui.Px(Theme.Width), _ui.Px(Theme.Height));
            StartPosition = FormStartPosition.CenterScreen;
            Font = _ui.Font(13);
            DoubleBuffered = true;
            Icon = Icon.ExtractAssociatedIcon(typeof(MainForm).Assembly.Location);
            BackgroundImageLayout = ImageLayout.None;
            _tips.OwnerDraw = true;
            _tips.Draw += (s, e) =>
            {
                e.Graphics.Clear(_ui.Field);
                using (var pen = new Pen(_ui.Line))
                    e.Graphics.DrawRectangle(pen, 0, 0, e.Bounds.Width - 1, e.Bounds.Height - 1);
                TextRenderer.DrawText(e.Graphics, e.ToolTipText, e.Font, e.Bounds, _ui.Ink,
                    TextFormatFlags.VerticalCenter | TextFormatFlags.HorizontalCenter | TextFormatFlags.NoPrefix);
            };
        }

        private void OnThemeClick(object sender, EventArgs e)
        {
            _cfg.DarkMode = !_cfg.DarkMode;
            ApplyTheme();
            _ipc.SaveDarkMode(_cfg.DarkMode);
        }

        // Repaint the existing controls, keeping uncommitted device choices intact.
        private void ApplyTheme()
        {
            _ui.Dark = _cfg.DarkMode;
            var old = BackgroundImage;
            BackgroundImage = Artwork.Create(_ui, ClientSize);
            if (old != null) old.Dispose();
            BackColor = _ui.Surface;
            ForeColor = _ui.Ink;
            foreach (Control child in Controls)
            {
                var label = child as Label;
                if (label != null) label.ForeColor = label.Font.Bold ? _ui.Ink : _ui.Muted;
                var field = child as SelectField;
                if (field != null) field.ApplyTheme();
            }
            _btnTheme.Icon = _ui.Dark ? Symbol.Sun : Symbol.Moon;
            _btnTheme.AccessibleName = _ui.Dark ? "切换到浅色模式" : "切换到深色模式";
            _tips.SetToolTip(_btnTheme, _btnTheme.AccessibleName);
            Invalidate(true);
        }

        // Keep taskbar minimize/restore and native dragging on the custom title area and poster.
        protected override CreateParams CreateParams
        {
            get
            {
                var cp = base.CreateParams;
                cp.Style |= 0x00020000 | 0x00080000; // WS_MINIMIZEBOX | WS_SYSMENU
                return cp;
            }
        }

        protected override void WndProc(ref Message m)
        {
            base.WndProc(ref m);
            if (m.Msg != 0x84 || m.Result != (IntPtr)1 || _ui == null) return; // WM_NCHITTEST, HTCLIENT
            var cursor = PointToClient(new Point(m.LParam.ToInt32()));
            if (cursor.Y < _ui.Px(75) || (cursor.X < _ui.Px(348) && cursor.Y < _ui.Px(406)))
                m.Result = (IntPtr)2; // HTCAPTION
        }

        private void BuildLayout()
        {
            SuspendLayout();
            _btnLaunch = ButtonAt("启动 osu!stable", Symbol.Play, ButtonStyle.Launch,
                27, 408, 294, 60, OnLaunchClick);

            Caption("音频控制台", 378, 14, 145, 46, 24, true);
            _status = new Control { Bounds = _ui.Rect(524, 23, 101, 29), Font = _ui.Font(13, true),
                Text = "等待游戏", AccessibleRole = AccessibleRole.StaticText };
            _status.Paint += PaintStatus;
            Controls.Add(_status);
            _btnTheme = ButtonAt("", Symbol.Moon, ButtonStyle.Plain, 817, 17, 40, 38, OnThemeClick);
            ButtonAt("", Symbol.Minus, ButtonStyle.Plain, 885, 17, 40, 38,
                (s, e) => WindowState = FormWindowState.Minimized, "最小化");
            ButtonAt("", Symbol.Close, ButtonStyle.Plain, 932, 17, 40, 38, (s, e) => Close(), "关闭");

            Caption("ASIO 设备", 412, 96, 160, 38, 18, true);
            ButtonAt("刷新", Symbol.Refresh, ButtonStyle.Plain, 771, 98, 81, 34, (s, e) =>
            {
                PopulateDrivers();
                SetFooter(_cmbDriver.Items.Count > 1 ? "已刷新 ASIO 设备列表。" : "未找到可用的 32 位 ASIO 驱动。");
            }, "重新扫描 ASIO 驱动");
            _btnDriverPanel = ButtonAt("驱动面板", Symbol.Panel, ButtonStyle.Plain,
                859, 98, 116, 34, OnDriverPanelClick);
            _cmbDriver = Dropdown("ASIO 设备", 380, 143, 588, false);
            _cmbDriver.SelectedIndexChanged += (s, e) =>
            {
                _tips.SetToolTip(_cmbDriver, _cmbDriver.Text);
                if (_suppressEvents) return;
                ReadUiToConfig();
                _ipc.SaveIni(_cfg);
            };
            Caption("采样率", 381, 202, 270, 24, 14);
            Caption("缓冲大小（采样）", 687, 202, 278, 24, 14);
            _cmbSampleRate = Dropdown("采样率", 380, 233, 282, false);
            _cmbSampleRate.Items.AddRange(new object[] { "跟随驱动", "44100 Hz", "48000 Hz", "88200 Hz",
                "96000 Hz", "176400 Hz", "192000 Hz", "352800 Hz", "384000 Hz" });
            _cmbBufferSize = Dropdown("缓冲大小（采样）", 686, 233, 282, true);
            _cmbBufferSize.Items.AddRange(new object[] { "硬件最小值", "驱动推荐值",
                "8", "16", "24", "32", "48", "64", "96", "128", "192", "256", "512" });
            _tips.SetToolTip(_cmbBufferSize, "选择预设或输入 4 到 4096 之间的采样数。");

            _chkAutoWatch = new Toggle(_ui)
            {
                Text = "自动连接 osu!", Bounds = _ui.Rect(382, 310, 280, 36), Font = _ui.Font(16, true)
            };
            _tips.SetToolTip(_chkAutoWatch, "从桌面或快捷方式打开 osu! 时，自动连接 ASIO。");
            Controls.Add(_chkAutoWatch);
            _chkAutoWatch.CheckedChanged += (s, e) =>
            {
                if (_suppressEvents) return;
                _cfg.AutoWatchProcess = _chkAutoWatch.Checked;
                _ipc.SaveIni(_cfg);
                SetFooter(_cfg.AutoWatchProcess ? "已开启自动连接，可以照常打开 osu!。" : "自动连接已关闭，可使用左侧按钮手动启动或连接。");
            };
            _lblAutoTarget = Caption("", 405, 346, 257, 26, 13);

            _chkNativeMusic = new Toggle(_ui)
            {
                Text = "BGM 使用游戏输出", Bounds = _ui.Rect(688, 310, 280, 36), Font = _ui.Font(16, true)
            };
            _tips.SetToolTip(_chkNativeMusic, "开启后，BGM 使用游戏内的输出设备，音效走 ASIO。关闭后两者都走 ASIO。已连接时需完全退出并重启 osu!。");
            Controls.Add(_chkNativeMusic);
            _chkNativeMusic.CheckedChanged += (s, e) =>
            {
                if (_suppressEvents) return;
                _cfg.NativeMusic = _chkNativeMusic.Checked;
                _ipc.SaveIni(_cfg);
                // Auto-connect reads the shared config before its completion callback.
                _ipc.PushConfig(_cfg);
                SetFooter(MusicRoutePending(_ipc.ReadState()) ? MusicRestartNotice :
                    _cfg.NativeMusic ? "BGM 使用游戏内的输出设备，音效走 ASIO。" : "BGM 和音效都走 ASIO。");
            };
            _lblMusicRoute = Caption("", 686, 346, 282, 26, 13);

            _lblFooterStatus = Caption("请在 osu! 游戏内调整音量和全局偏移。", 405, 411, 302, 52, 13);
            _btnTestChime = ButtonAt("试音", Symbol.Note, ButtonStyle.Outline, 721, 414, 100, 46,
                OnTestChimeClick, "通过 ASIO 播放一段测试音");
            ButtonAt("应用设置", Symbol.Check, ButtonStyle.Apply, 833, 414, 135, 46,
                OnApplyAsioClick, "保存设备设置，已连接时会重启 ASIO 音频流。");
            ApplyTheme();
            ResumeLayout(false);
        }

        private void PaintStatus(object sender, PaintEventArgs e)
        {
            var g = e.Graphics;
            g.SmoothingMode = SmoothingMode.AntiAlias;
            Color c = _isAsioRunning ? _ui.Mint : _isHookAlive ? _ui.Amber :
                _cfg.AutoWatchProcess ? _ui.Rose : _ui.Muted;
            Theme.Box(g, 0, 0, _status.Width - 1, _status.Height - 1, _ui.Px(15), Color.FromArgb(_ui.Dark ? 39 : 26, c));
            using (var dot = new SolidBrush(c))
                g.FillEllipse(dot, _ui.Px(13), _ui.Px(11), _ui.Px(7), _ui.Px(7));
            TextRenderer.DrawText(g, _status.Text, _status.Font, _ui.Rect(27, 0, 73, 29), c,
                TextFormatFlags.VerticalCenter | TextFormatFlags.SingleLine | TextFormatFlags.NoPadding);
        }

        private Label Caption(string text, int x, int y, int w, int h, int size, bool bold = false)
        {
            var label = new Label
            {
                Bounds = _ui.Rect(x, y, w, h), Text = text, TextAlign = ContentAlignment.MiddleLeft,
                Font = _ui.Font(size, bold),
                AutoEllipsis = true, UseMnemonic = false
            };
            Controls.Add(label);
            return label;
        }

        private ActionButton ButtonAt(string text, Symbol icon, ButtonStyle style, int x, int y,
            int w, int h, EventHandler click, string tip = null)
        {
            var button = new ActionButton(_ui, style, icon)
            {
                Text = text, AccessibleName = text.Length == 0 ? tip : text, Bounds = _ui.Rect(x, y, w, h),
                Font = _ui.Font(style == ButtonStyle.Launch ? 20 : 14, style != ButtonStyle.Plain)
            };
            if (tip != null) _tips.SetToolTip(button, tip);
            button.Click += click;
            Controls.Add(button);
            return button;
        }

        private ComboBox Dropdown(string name, int x, int y, int width, bool editable)
        {
            var field = new SelectField(_ui, _ui.Rect(x, y, width, 42), name, editable);
            Controls.Add(field);
            return field.Input;
        }
    }
}
