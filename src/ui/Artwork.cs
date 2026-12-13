using System;
using System.Drawing;
using System.Drawing.Drawing2D;
using System.Drawing.Text;

namespace OsuAsioControl
{
    internal static class Artwork
    {
        // Rasterize only on startup and theme changes.
        internal static Bitmap Create(Theme ui, Size size)
        {
            var canvas = new Bitmap(size.Width, size.Height);
            using (var g = Graphics.FromImage(canvas))
            {
                g.Clear(ui.Surface);
                g.SmoothingMode = SmoothingMode.AntiAlias;
                g.TextRenderingHint = TextRenderingHint.AntiAliasGridFit;
                g.InterpolationMode = InterpolationMode.HighQualityBicubic;
                g.ScaleTransform(ui.Scale, ui.Scale);
                DrawPoster(g, ui);
                using (var pen = new Pen(ui.Line))
                {
                    g.DrawLine(pen, 348, 0, 348, Theme.Height);
                    g.DrawLine(pen, 380, 75, 968, 75);
                    g.DrawLine(pen, 380, 297, 968, 297);
                    g.DrawLine(pen, 380, 388, 968, 388);
                    g.DrawLine(pen, 870, 26, 870, 48);
                }
                Theme.Glyph(g, Symbol.Headphones, 379, 103, 24, ui.Dark ? ui.Rose : Theme.Pink);
                Theme.Glyph(g, Symbol.Folder, 380, 351, 17, ui.Muted);
                Theme.Glyph(g, Symbol.Info, 380, 429, 17, ui.Muted);
                using (var border = new Pen(Color.FromArgb(36, ui.Ink)))
                    g.DrawRectangle(border, 0, 0, Theme.Width - 1, Theme.Height - 1);
            }
            return canvas;
        }

        private static void DrawPoster(Graphics g, Theme ui)
        {
            var state = g.Save();
            g.SetClip(new Rectangle(0, 0, 348, 406));
            Color top = ui.Dark ? Color.FromArgb(41, 34, 56) : Color.FromArgb(255, 242, 248);
            Color bottom = ui.Dark ? Color.FromArgb(151, 59, 111) : Color.FromArgb(255, 130, 179);
            Color accent = ui.Dark ? ui.Rose : Theme.Pink;
            using (var bg = new LinearGradientBrush(new Rectangle(-1, -1, 350, 408), top, bottom, 76f))
                g.FillRectangle(bg, 0, 0, 348, 406);
            using (var dots = new SolidBrush(Color.FromArgb(ui.Dark ? 40 : 125, Color.White)))
            {
                for (int y = 4; y < 406; y += 11)
                for (int x = 4; x < 348; x += 11)
                {
                    float r = Math.Max(0, Math.Min(2.5f, (x - y - 176) / 47f));
                    r = Math.Max(r, Math.Min(2.4f, (y - x * 0.4f - 194) / 64f));
                    if (r > 0.4f) g.FillEllipse(dots, x - r, y - r, r * 2, r * 2);
                }
            }
            using (var ring = new Pen(Color.FromArgb(ui.Dark ? 87 : 140, Color.White), 3))
            using (var disc = new SolidBrush(Color.FromArgb(ui.Dark ? 60 : 76, ui.Dark ? accent : Color.White)))
            {
                g.DrawEllipse(ring, -39, 86, 426, 426);
                g.FillEllipse(disc, -23, 102, 394, 394);
                g.DrawEllipse(ring, -7, 118, 362, 362);
            }

            // Echo the headphones and hair highlights in the accent colours.
            Star(g, 48, 123, 15, Color.White);
            Star(g, 69, 108, 6, accent);
            Star(g, 288, 102, 11, Color.White);
            Star(g, 319, 307, 14, Color.White);
            Star(g, 21, 281, 7, Color.White);
            var tilt = g.Save();
            g.TranslateTransform(308, 139);
            g.RotateTransform(14);
            Theme.Glyph(g, Symbol.Note, -16, -16, 32, accent);
            g.Restore(tilt);
            using (var p = new Pen(accent, 5) { StartCap = LineCap.Round, EndCap = LineCap.Round })
            {
                g.DrawLine(p, 26, 173, 36, 182);
                g.DrawLine(p, 17, 190, 29, 194);
            }
            using (var stream = typeof(Artwork).Assembly.GetManifestResourceStream("mascot.png"))
            using (var character = Image.FromStream(stream))
            {
                float w = 344, h = w * character.Height / character.Width;
                g.DrawImage(character, (348 - w) / 2f, 79, w, h);
            }
            using (var wave = new GraphicsPath())
            {
                wave.AddBezier(-4, 371, 95, 406, 223, 408, 352, 353);
                wave.AddLine(352, 353, 352, 410);
                wave.AddLine(352, 410, -4, 410);
                wave.CloseFigure();
                using (var edge = new Pen(Color.FromArgb(158, ui.Surface), 11))
                    g.DrawPath(edge, wave);
                using (var fill = new SolidBrush(ui.Surface)) g.FillPath(fill, wave);
            }
            Star(g, 34, 348, 12, Color.White);
            Star(g, 301, 345, 9, Color.White);
            DrawBrand(g, ui);
            g.Restore(state);
        }

        private static void DrawBrand(Graphics g, Theme ui)
        {
            using (var rose = new SolidBrush(Theme.Pink))
            using (var ink = new SolidBrush(ui.Ink))
            using (var shadow = new SolidBrush(Color.FromArgb(52, ui.Dark ? Color.Black : ui.Rose)))
            using (var osu = new Font("Segoe UI", 21, FontStyle.Bold, GraphicsUnit.Pixel))
            using (var title = new Font("Segoe UI", 33, FontStyle.Bold, GraphicsUnit.Pixel))
            {
                g.FillEllipse(shadow, 31, 21, 58, 58);
                g.FillEllipse(Brushes.White, 31, 18, 58, 58);
                g.FillEllipse(rose, 34.5f, 21.5f, 51, 51);
                using (var center = new StringFormat { Alignment = StringAlignment.Center, LineAlignment = StringAlignment.Center })
                    g.DrawString("osu!", osu, Brushes.White, new RectangleF(31, 16, 58, 58), center);
                g.DrawString("ASIO Bridge", title, ink, 101, 23);
            }
        }

        private static void Star(Graphics g, int x, int y, float r, Color color)
        {
            using (var b = new SolidBrush(color))
            using (var path = new GraphicsPath())
            {
                path.AddBezier(x, y - r, x + r * .18f, y - 3, x + 3, y - r * .18f, x + r, y);
                path.AddBezier(x + r, y, x + 3, y + r * .18f, x + r * .18f, y + 3, x, y + r);
                path.AddBezier(x, y + r, x - r * .18f, y + 3, x - 3, y + r * .18f, x - r, y);
                path.AddBezier(x - r, y, x - 3, y - r * .18f, x - r * .18f, y - 3, x, y - r);
                g.FillPath(b, path);
            }
        }
    }
}
