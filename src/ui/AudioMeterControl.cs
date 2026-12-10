using System;
using System.Drawing;
using System.Drawing.Drawing2D;
using System.Windows.Forms;

namespace OsuAsioControl
{
    public class AudioMeterControl : Control
    {
        private float _masterL, _masterR;
        private float _holdL, _holdR;
        private float _musicLevel, _sfxLevel;

        public AudioMeterControl()
        {
            SetStyle(ControlStyles.AllPaintingInWmPaint | ControlStyles.OptimizedDoubleBuffer | ControlStyles.UserPaint | ControlStyles.ResizeRedraw, true);
            BackColor = Color.FromArgb(16, 20, 34);
        }

        public void SetLevels(float masterL, float masterR, float musicL, float musicR, float sfxL, float sfxR)
        {
            _masterL = Smooth(_masterL, LinearToNormDb(masterL));
            _masterR = Smooth(_masterR, LinearToNormDb(masterR));
            _holdL = (_masterL >= _holdL) ? _masterL : Math.Max(0f, _holdL - 0.012f);
            _holdR = (_masterR >= _holdR) ? _masterR : Math.Max(0f, _holdR - 0.012f);

            float mus = Math.Max(musicL, musicR);
            float sfx = Math.Max(sfxL, sfxR);
            _musicLevel = Smooth(_musicLevel, LinearToNormDb(mus));
            _sfxLevel = Smooth(_sfxLevel, LinearToNormDb(sfx));
            Invalidate();
        }

        private static float Smooth(float prev, float next)
        {
            if (next >= prev) return prev * 0.35f + next * 0.65f;
            return prev * 0.84f + next * 0.16f;
        }

        private static float LinearToNormDb(float lin)
        {
            if (lin <= 0.0005f) return 0f;
            double db = 20.0 * Math.Log10(lin);
            double norm = (db + 54.0) / 54.0;
            if (norm < 0.0) return 0f;
            if (norm > 1.0) return 1f;
            return (float)norm;
        }

        protected override void OnPaint(PaintEventArgs e)
        {
            var g = e.Graphics;
            g.SmoothingMode = SmoothingMode.AntiAlias;
            g.Clear(BackColor);

            int padX = 10;
            int labelW = 46;
            int barX = padX + labelW;
            int barW = Math.Max(40, Width - barX - 12);

            using (var font = new Font("Segoe UI Semibold", 8.2f))
            using (var dimBrush = new SolidBrush(Color.FromArgb(150, 165, 195)))
            using (var trackBrush = new SolidBrush(Color.FromArgb(26, 32, 52)))
            {
                DrawMeterRow(g, "OUT L", padX, 8, barX, barW, 13, _masterL, _holdL, font, dimBrush, trackBrush, true);
                DrawMeterRow(g, "OUT R", padX, 27, barX, barW, 13, _masterR, _holdR, font, dimBrush, trackBrush, true);
                DrawMeterRow(g, "BGM", padX, 49, barX, barW, 9, _musicLevel, -1f, font, dimBrush, trackBrush, false);
                DrawMeterRow(g, "SFX", padX, 63, barX, barW, 9, _sfxLevel, -1f, font, dimBrush, trackBrush, false);
            }

            // dB scale ticks at bottom
            int tickY = 76;
            using (var tickFont = new Font("Consolas", 7.2f))
            using (var tickBrush = new SolidBrush(Color.FromArgb(100, 116, 148)))
            {
                string[] labels = { "-48", "-36", "-24", "-12", "-6", "0dB" };
                float[] fracs = { 6f / 54f, 18f / 54f, 30f / 54f, 42f / 54f, 48f / 54f, 1.0f };
                for (int i = 0; i < labels.Length; i++)
                {
                    float tx = barX + barW * fracs[i];
                    var sz = g.MeasureString(labels[i], tickFont);
                    float lx = Math.Min(Width - sz.Width - 2, Math.Max(barX, tx - sz.Width * 0.5f));
                    g.DrawString(labels[i], tickFont, tickBrush, lx, tickY);
                }
            }
        }

        private void DrawMeterRow(Graphics g, string label, int padX, int y, int barX, int barW, int barH,
            float level, float hold, Font font, Brush labelBrush, Brush trackBrush, bool isMaster)
        {
            g.DrawString(label, font, labelBrush, padX, y - 2);
            var rect = new Rectangle(barX, y, barW, barH);
            g.FillRectangle(trackBrush, rect);

            int fillW = (int)(barW * level);
            if (fillW > 1)
            {
                var fillRect = new Rectangle(barX, y, fillW, barH);
                using (var grad = new LinearGradientBrush(rect, Color.FromArgb(56, 189, 248), Color.FromArgb(255, 102, 170), 0f))
                {
                    if (isMaster)
                    {
                        var cb = new ColorBlend();
                        cb.Positions = new[] { 0.0f, 0.58f, 0.85f, 1.0f };
                        cb.Colors = new[]
                        {
                            Color.FromArgb(56, 189, 248),
                            Color.FromArgb(168, 85, 247),
                            Color.FromArgb(255, 102, 170),
                            Color.FromArgb(251, 113, 133)
                        };
                        grad.InterpolationColors = cb;
                    }
                    g.FillRectangle(grad, fillRect);
                }
            }

            // Subtle segment notches
            using (var segPen = new Pen(Color.FromArgb(95, 16, 20, 34), 1f))
            {
                for (int sx = barX + 10; sx < barX + barW; sx += 10)
                {
                    g.DrawLine(segPen, sx, y, sx, y + barH);
                }
            }

            if (hold > 0.02f)
            {
                int hx = barX + (int)(barW * hold);
                using (var holdBrush = new SolidBrush(hold > 0.92f ? Color.FromArgb(255, 90, 110) : Color.FromArgb(245, 248, 255)))
                {
                    g.FillRectangle(holdBrush, Math.Min(barX + barW - 2, hx), y, 2, barH);
                }
            }
        }
    }
}
