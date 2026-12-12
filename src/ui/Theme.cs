using System;
using System.Drawing;
using System.Drawing.Drawing2D;
using System.Windows.Forms;

namespace OsuAsioControl
{
    // One palette per window. Custom controls keep this reference when the theme changes.
    internal sealed class Theme
    {
        internal const int Width = 1000, Height = 568;
        internal static readonly Color Monitor = Color.FromArgb(42, 38, 56);
        internal static readonly Color Pink = Color.FromArgb(242, 66, 132);
        internal bool Dark;
        internal Color Surface { get { return Dark ? Color.FromArgb(26, 24, 35) : Color.White; } }
        internal Color Ink { get { return Dark ? Color.FromArgb(248, 245, 253) : Monitor; } }
        internal Color Muted { get { return Dark ? Color.FromArgb(193, 187, 209) : Color.FromArgb(106, 101, 122); } }
        internal Color Rose { get { return Dark ? Color.FromArgb(255, 137, 186) : Color.FromArgb(198, 34, 99); } }
        internal Color Blush { get { return Dark ? Color.FromArgb(71, 40, 63) : Color.FromArgb(255, 236, 244); } }
        internal Color Line { get { return Dark ? Color.FromArgb(68, 63, 83) : Color.FromArgb(228, 225, 235); } }
        internal Color Field { get { return Dark ? Color.FromArgb(38, 35, 49) : Color.FromArgb(248, 247, 251); } }
        internal Color Mint { get { return Dark ? Color.FromArgb(102, 232, 184) : Color.FromArgb(18, 131, 99); } }
        internal Color Amber { get { return Dark ? Color.FromArgb(255, 201, 132) : Color.FromArgb(157, 98, 20); } }
        internal readonly float Scale;

        internal Theme(float scale) { Scale = scale; }
        internal int Px(float value) { return (int)Math.Round(value * Scale); }
        internal Rectangle Rect(int x, int y, int w, int h)
        {
            return Rectangle.FromLTRB(Px(x), Px(y), Px(x + w), Px(y + h));
        }

        internal Font Font(float size, bool bold = false)
        {
            return new Font("Microsoft YaHei UI", size * Scale,
                bold ? FontStyle.Bold : FontStyle.Regular, GraphicsUnit.Pixel);
        }

        internal static GraphicsPath Round(float x, float y, float w, float h, float radius)
        {
            var path = new GraphicsPath();
            float d = Math.Min(Math.Min(w, h), radius * 2);
            path.AddArc(x, y, d, d, 180, 90);
            path.AddArc(x + w - d, y, d, d, 270, 90);
            path.AddArc(x + w - d, y + h - d, d, d, 0, 90);
            path.AddArc(x, y + h - d, d, d, 90, 90);
            path.CloseFigure();
            return path;
        }

        internal static void Box(Graphics g, float x, float y, float w, float h,
            float radius, Color color, Color border = default(Color))
        {
            using (var path = Round(x, y, w, h, radius))
            using (var brush = new SolidBrush(color))
            {
                g.FillPath(brush, path);
                if (!border.IsEmpty) using (var pen = new Pen(border)) g.DrawPath(pen, path);
            }
        }

        internal static void Glyph(Graphics g, Symbol symbol, float x, float y, float size, Color color)
        {
            var state = g.Save();
            g.TranslateTransform(x, y);
            g.ScaleTransform(size / 24, size / 24);
            using (var p = new Pen(color, 2f) { StartCap = LineCap.Round, EndCap = LineCap.Round, LineJoin = LineJoin.Round })
            using (var b = new SolidBrush(color))
            {
                switch (symbol)
                {
                    case Symbol.Headphones:
                        g.DrawArc(p, 3, 3, 18, 18, 180, 180);
                        using (var left = Round(3, 12, 5, 8, 2)) g.DrawPath(p, left);
                        using (var right = Round(16, 12, 5, 8, 2)) g.DrawPath(p, right);
                        break;
                    case Symbol.Refresh:
                        g.DrawArc(p, 4, 4, 16, 16, -46, 288);
                        g.DrawLines(p, new[] { new Point(19, 3), new Point(19, 8), new Point(14, 8) });
                        break;
                    case Symbol.Moon:
                        using (var moon = new GraphicsPath())
                        {
                            moon.AddBezier(10, 2, 1, 4, 0, 15, 7, 20);
                            moon.AddBezier(7, 20, 13, 24, 20, 20, 22, 14);
                            moon.AddBezier(22, 14, 13, 17, 7, 10, 10, 2);
                            g.DrawPath(p, moon);
                        }
                        g.DrawLine(p, 17, 3, 17, 8);
                        g.DrawLine(p, 14.5f, 5.5f, 19.5f, 5.5f);
                        break;
                    case Symbol.Sun:
                        g.DrawEllipse(p, 7, 7, 10, 10);
                        g.TranslateTransform(12, 12);
                        for (int i = 0; i < 8; i++)
                        {
                            g.DrawLine(p, 8.5f, 0, 11, 0);
                            g.RotateTransform(45);
                        }
                        break;
                    case Symbol.Panel:
                        using (var frame = Round(2, 4, 20, 16, 3)) g.DrawPath(p, frame);
                        g.DrawLine(p, 3, 9, 21, 9);
                        g.DrawLine(p, 8, 10, 8, 19);
                        break;
                    case Symbol.Note:
                        g.DrawLines(p, new[] { new Point(9, 17), new Point(9, 6), new Point(20, 3), new Point(20, 14) });
                        g.FillEllipse(b, 2, 14, 8, 7);
                        g.FillEllipse(b, 13, 11, 8, 7);
                        break;
                    case Symbol.Check:
                        g.DrawLines(p, new[] { new Point(4, 12), new Point(10, 18), new Point(21, 6) });
                        break;
                    case Symbol.Play:
                        g.FillPolygon(b, new[] { new Point(6, 2), new Point(22, 12), new Point(6, 22) });
                        break;
                    case Symbol.Arrow:
                        g.DrawLines(p, new[] { new Point(9, 5), new Point(16, 12), new Point(9, 19) });
                        break;
                    case Symbol.Folder:
                        g.DrawPolygon(p, new[] { new Point(2, 5), new Point(9, 5), new Point(12, 8),
                            new Point(22, 8), new Point(22, 20), new Point(2, 20) });
                        break;
                    case Symbol.Info:
                        g.DrawEllipse(p, 2, 2, 20, 20);
                        g.DrawLine(p, 12, 11, 12, 16);
                        g.FillEllipse(b, 10.7f, 6.3f, 2.6f, 2.6f);
                        break;
                    case Symbol.Close:
                        g.DrawLine(p, 5, 5, 19, 19);
                        g.DrawLine(p, 19, 5, 5, 19);
                        break;
                    case Symbol.Minus:
                        g.DrawLine(p, 4, 12, 20, 12);
                        break;
                    case Symbol.Wave:
                        for (int i = 0; i < 5; i++)
                        {
                            int dy = i == 2 ? 10 : i % 2 == 0 ? 3 : 6;
                            g.DrawLine(p, 2 + 5 * i, 12 - dy, 2 + 5 * i, 12 + dy);
                        }
                        break;
                }
            }
            g.Restore(state);
        }
    }

    internal enum Symbol { Headphones, Refresh, Moon, Sun, Panel, Note, Check, Play, Arrow, Folder, Info, Close, Minus, Wave }
    internal enum ButtonStyle { Plain, Outline, Apply, Launch, Monitor }

    internal sealed class ActionButton : Button
    {
        private readonly ButtonStyle _style;
        private readonly Theme _ui;
        internal Symbol Icon;
        private bool _hover, _pressed;

        internal ActionButton(Theme ui, ButtonStyle style, Symbol icon)
        {
            _ui = ui;
            _style = style;
            Icon = icon;
            DoubleBuffered = true;
            FlatStyle = FlatStyle.Flat;
            FlatAppearance.BorderSize = 0;
            Cursor = Cursors.Hand;
            UseMnemonic = false;
        }

        protected override void OnMouseEnter(EventArgs e) { base.OnMouseEnter(e); _hover = true; Invalidate(); }
        protected override void OnMouseLeave(EventArgs e) { base.OnMouseLeave(e); _hover = false; Invalidate(); }
        protected override void OnMouseDown(MouseEventArgs e) { base.OnMouseDown(e); _pressed = true; Invalidate(); }
        protected override void OnMouseUp(MouseEventArgs e) { base.OnMouseUp(e); _pressed = false; Invalidate(); }
        protected override void OnLostFocus(EventArgs e) { base.OnLostFocus(e); _pressed = false; Invalidate(); }

        protected override void OnPaint(PaintEventArgs e)
        {
            var g = e.Graphics;
            bool hot = Enabled && _hover;
            bool launch = _style == ButtonStyle.Launch;
            bool monitor = _style == ButtonStyle.Monitor;
            bool apply = _style == ButtonStyle.Apply;
            bool outline = _style == ButtonStyle.Outline;
            bool themeButton = Icon == Symbol.Moon || Icon == Symbol.Sun;
            g.Clear(monitor ? Theme.Monitor : _ui.Surface);
            g.SmoothingMode = SmoothingMode.AntiAlias;
            Color fg = hot ? _ui.Rose : outline ? _ui.Ink : _ui.Muted;
            Color border = outline ? _ui.Line : Color.Empty;
            Color bg = hot ? _ui.Blush : _ui.Surface;
            if (monitor)
            {
                fg = Color.FromArgb(220, 214, 236);
                bg = hot ? Color.FromArgb(70, 62, 88) : Theme.Monitor;
            }
            else if (apply)
            {
                fg = _ui.Dark ? Theme.Monitor : Color.White;
                bg = _ui.Dark ? (hot ? Color.FromArgb(255, 173, 206) : _ui.Rose)
                    : (hot ? Color.FromArgb(70, 62, 88) : Theme.Monitor);
            }
            else if (launch) fg = Color.White;
            else if (themeButton) fg = _ui.Dark ? _ui.Amber : _ui.Rose;
            if (!Enabled) { fg = Color.FromArgb(153, 149, 165); bg = monitor ? Theme.Monitor : _ui.Field; }

            float s = _ui.Scale;
            float w = Width / s, h = Height / s;
            var state = g.Save();
            g.ScaleTransform(s, s);
            if (launch && Enabled)
            {
                Theme.Box(g, 1, 5, w - 2, h - 6, 17, _ui.Dark ? Color.FromArgb(121, 40, 80) : Color.FromArgb(255, 196, 220));
                using (var path = Theme.Round(1, _pressed ? 4 : 1, w - 2, h - 6, 17))
                using (var grad = new LinearGradientBrush(new Point(0, 0), new Point((int)w, 0),
                    hot ? Color.FromArgb(255, 103, 162) : Color.FromArgb(255, 80, 147),
                    hot ? Theme.Pink : Color.FromArgb(235, 47, 114)))
                {
                    g.FillPath(grad, path);
                    g.SetClip(path);
                    using (var accent = new Pen(Color.FromArgb(35, Color.White), 9))
                    {
                        for (int i = 0; i < 3; i++)
                            g.DrawLine(accent, w - 15 + i * 17, 0, w - 49 + i * 17, h);
                    }
                }
            }
            else Theme.Box(g, 0.6f, 0.6f, w - 1.2f, h - 1.2f, 10, bg, border);
            float cy = h / 2 - (launch ? 2 : 0) + (_pressed ? 1 : 0);
            float iconSize = launch ? 23 : themeButton ? 20 : 17;
            float gap = Text.Length == 0 ? 0 : launch ? 9 : 6;
            var flags = TextFormatFlags.SingleLine | TextFormatFlags.NoPadding | TextFormatFlags.NoPrefix;
            int tw = Text.Length == 0 ? 0 : TextRenderer.MeasureText(Text, Font, Size.Empty, flags).Width;
            float x = (w - iconSize - gap - tw / s) / 2;
            Theme.Glyph(g, Icon, x, cy - iconSize / 2, iconSize, fg);
            g.Restore(state);
            if (tw > 0)
            {
                TextRenderer.DrawText(g, Text, Font,
                    new Rectangle(_ui.Px(x + iconSize + gap), _ui.Px(cy - h / 2), tw + 2, Height),
                    fg, flags | TextFormatFlags.VerticalCenter);
            }
            if (Focused && ShowFocusCues)
                ControlPaint.DrawFocusRectangle(g, Rectangle.Inflate(ClientRectangle, -6, -6), fg, bg);
        }
    }

    internal sealed class Toggle : CheckBox
    {
        private readonly Theme _ui;

        internal Toggle(Theme ui)
        {
            _ui = ui;
            DoubleBuffered = true;
            Cursor = Cursors.Hand;
            AutoSize = false;
            UseMnemonic = false;
        }

        protected override void OnPaint(PaintEventArgs e)
        {
            var g = e.Graphics;
            g.Clear(BackColor);
            g.SmoothingMode = SmoothingMode.AntiAlias;
            int x = Width - _ui.Px(40), y = (Height - _ui.Px(22)) / 2;
            TextRenderer.DrawText(g, Text, Font, new Rectangle(0, 0, x - _ui.Px(4), Height), _ui.Ink,
                TextFormatFlags.SingleLine | TextFormatFlags.VerticalCenter | TextFormatFlags.NoPadding);
            Theme.Box(g, x, y, _ui.Px(39), _ui.Px(22), _ui.Px(11),
                Checked ? Theme.Pink : _ui.Dark ? Color.FromArgb(96, 88, 116) : Color.FromArgb(192, 189, 203));
            g.FillEllipse(Brushes.White, x + _ui.Px(Checked ? 20 : 3), y + _ui.Px(3), _ui.Px(16), _ui.Px(16));
            if (Focused && ShowFocusCues) ControlPaint.DrawFocusRectangle(g, ClientRectangle);
        }
    }
}
