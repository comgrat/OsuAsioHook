using System;
using System.Drawing;
using System.Drawing.Drawing2D;
using System.Windows.Forms;

namespace OsuAsioControl
{
    internal sealed class OutputMonitor : Panel
    {
        private readonly Theme _ui;
        private readonly ActionButton _details, _reset;
        private readonly Font _title, _number, _small;
        private OsuAsioSharedState _state;
        private bool _expanded, _live, _probe;
        private string _driver = "";
        private static readonly Color Secondary = Color.FromArgb(197, 191, 211);
        private static readonly Color Accent = Color.FromArgb(255, 135, 182);

        internal OutputMonitor(Theme ui, EventHandler reset)
        {
            _ui = ui;
            DoubleBuffered = true;
            Bounds = ui.Rect(380, 361, 588, 144);
            _title = ui.Font(16, true);
            _small = ui.Font(13);
            _number = new Font("Segoe UI", 26 * ui.Scale, FontStyle.Bold, GraphicsUnit.Pixel);
            _details = new ActionButton(ui, ButtonStyle.Monitor, Symbol.Arrow)
            {
                Text = "详情", Font = _small, Bounds = ui.Rect(496, 12, 76, 30)
            };
            _details.Click += (s, e) =>
            {
                _expanded = !_expanded;
                _details.Text = _expanded ? "概览" : "详情";
                _reset.Visible = !_expanded;
                Invalidate();
            };
            _reset = new ActionButton(ui, ButtonStyle.Monitor, Symbol.Refresh)
            {
                AccessibleName = "清零 XRuns", Bounds = ui.Rect(512, 64, 30, 26), Enabled = false
            };
            _reset.Click += reset;
            Controls.Add(_details);
            Controls.Add(_reset);
        }

        internal Control ResetButton { get { return _reset; } }

        internal unsafe void UpdateState(OsuAsioSharedState state, bool live)
        {
            if (!live && !_live) return; // Retain the last standalone test while idle.
            _live = live;
            _probe = false;
            _reset.Enabled = live;
            _state = live ? state : new OsuAsioSharedState();
            _driver = live ? SharedIpcClient.ReadFixedString(state.activeDriverName, 128) : "";
            Invalidate();
        }

        internal void ShowProbe(ProbeResult result)
        {
            if (_live) return;
            _probe = result.Success;
            _driver = _probe ? result.ActiveDriverName : "";
            _state = new OsuAsioSharedState
            {
                sampleRate = result.SampleRate, sampleType = result.SampleType,
                bufferSize = result.BufferSize, outputLatencySamples = result.LatencySamples
            };
            Invalidate();
        }

        private void Print(Graphics g, string text, int x, int y, int w, int h, Font font, Color color)
        {
            TextRenderer.DrawText(g, text, font, _ui.Rect(x, y, w, h), color, TextFormatFlags.NoPadding |
                TextFormatFlags.NoPrefix | TextFormatFlags.EndEllipsis | TextFormatFlags.VerticalCenter | TextFormatFlags.SingleLine);
        }

        protected override void OnPaint(PaintEventArgs e)
        {
            var g = e.Graphics;
            g.SmoothingMode = SmoothingMode.AntiAlias;
            var state = g.Save();
            g.ScaleTransform(_ui.Scale, _ui.Scale);
            Theme.Box(g, 0, 0, 587, 143, 19, Theme.Monitor, _ui.Dark ? _ui.Line : Color.Empty);
            Theme.Glyph(g, Symbol.Wave, 22, 16, 21, Accent);
            using (var line = new Pen(Color.FromArgb(36, Color.White)))
            {
                g.DrawLine(line, 22, 54, 565, 54);
                if (!_expanded) for (int i = 1; i < 4; i++)
                    g.DrawLine(line, i * 143 + 6, 79, i * 143 + 6, 118);
            }
            g.Restore(state);
            Print(g, _probe ? "试音结果" : "实时监测", 52, 10, 79, 33, _title, Color.White);
            string driver = string.IsNullOrEmpty(_driver) ? (_live ? "正在连接驱动" : "等待音频流") : _driver;
            if ((_live || _probe) && _state.sampleRate > 0)
                driver += "   ·   " + _state.sampleRate.ToString("0") + " Hz";
            Print(g, driver, 136, 10, 350, 33, _small, Secondary);
            if (_expanded) DrawDetails(g);
            else DrawOverview(g);
        }

        private void DrawOverview(Graphics g)
        {
            bool ready = (_live || _probe) && _state.sampleRate > 0;
            double ms = ready ? 1000.0 / _state.sampleRate : 0;
            Metric(g, 24, "输出延迟", ready ? (_state.outputLatencySamples * ms).ToString("0.00") : "—", "ms", Accent);
            Metric(g, 168, "缓冲时长", ready ? (_state.bufferSize * ms).ToString("0.00") : "—", "ms", Color.White);
            Metric(g, 311, "CPU 占用", _live ? _state.cpuLoadPercent.ToString("0.0") : "—", "%", Color.White);
            Metric(g, 454, "XRuns", _live ? _state.xrunCount.ToString() : "—", "",
                _live && _state.xrunCount != 0 ? Color.FromArgb(255, 201, 132) : Color.White);
        }

        private void Metric(Graphics g, int x, string name, string value, string unit, Color color)
        {
            Print(g, name, x, 63, 110, 26, _small, Secondary);
            Print(g, value, x, 87, unit == "" ? 112 : 94, 40, _number, color);
            if (unit.Length == 0) return;
            int width = TextRenderer.MeasureText(g, value, _number, Size.Empty, TextFormatFlags.NoPadding).Width;
            Print(g, unit, x + Math.Min(96, (int)(width / _ui.Scale) + 5), 100, 24, 23, _small, Secondary);
        }

        private static string Db(float peak)
        {
            return peak > .0005f ? (20 * Math.Log10(peak)).ToString("0.0") : "−∞";
        }

        private void DrawDetails(Graphics g)
        {
            var st = _state;
            string format = (_live || _probe) && st.sampleRate > 0
                ? string.Format("{0}    ·    缓冲 {1} 采样    ·    输出延迟 {2} 采样",
                    AsioRegistry.FormatSampleType(st.sampleType), st.bufferSize, st.outputLatencySamples)
                : "连接或试音后显示驱动格式、缓冲和输出延迟。";
            Print(g, format, 24, 60, 540, 23, _small, Color.White);
            if (!_live) return;
            string peaks = string.Format("峰值 (dBFS)     L {0}     R {1}     音乐 {2}     音效 {3}",
                Db(st.peakL), Db(st.peakR), Db(Math.Max(st.musicPeakL, st.musicPeakR)), Db(Math.Max(st.sfxPeakL, st.sfxPeakR)));
            Print(g, peaks, 24, 84, 540, 23, _small, Accent);
            string music = st.musicPlaying != 0
                ? string.Format("{0:0.0} / {1:0.0} s   {2:0.00}×   {3:0} Hz",
                    st.musicPositionMs / 1000, st.musicLengthMs / 1000, st.musicRateRatio, st.musicEffectiveFreq)
                : "未播放";
            Print(g, string.Format("BASS {0} / FX {1}    ·    复音 {2}    ·    样本 {3}    ·    {4}",
                st.hookedBassCount, st.hookedBassFxCount, st.activeSampleVoices, st.loadedSampleCount, music),
                24, 108, 540, 23, _small, Secondary);
        }

        protected override void Dispose(bool disposing)
        {
            if (disposing) { _title.Dispose(); _small.Dispose(); _number.Dispose(); }
            base.Dispose(disposing);
        }
    }
}
