using System;
using System.Drawing;
using System.Drawing.Drawing2D;
using System.Windows.Forms;

namespace OsuAsioControl
{
    // Keep the native dropdown, keyboard search, IME and editable buffer field.
    internal sealed class SelectField : Panel
    {
        internal readonly ComboBox Input;
        private readonly Theme _ui;

        internal SelectField(Theme ui, Rectangle bounds, string name, bool editable)
        {
            _ui = ui;
            Bounds = bounds;
            DoubleBuffered = true;
            Cursor = Cursors.Hand;
            Input = new ComboBox
            {
                AccessibleName = name,
                DropDownStyle = editable ? ComboBoxStyle.DropDown : ComboBoxStyle.DropDownList,
                Font = ui.Font(14),
                FlatStyle = FlatStyle.Flat,
                DrawMode = DrawMode.OwnerDrawFixed,
                ItemHeight = ui.Px(26),
                Width = Width - ui.Px(22),
                DropDownWidth = Width,
                Cursor = editable ? Cursors.IBeam : Cursors.Hand
            };
            Input.DrawItem += DrawItem;
            Input.GotFocus += (s, e) => Invalidate();
            Input.LostFocus += (s, e) => Invalidate();
            Input.DropDown += (s, e) => Invalidate();
            Input.DropDownClosed += (s, e) => Invalidate();
            Controls.Add(Input);
            Input.HandleCreated += (s, e) => PositionInput();
            PositionInput();
        }

        internal void ApplyTheme()
        {
            Input.BackColor = _ui.Field;
            Input.ForeColor = _ui.Ink;
        }

        private void PositionInput()
        {
            int inset = Input.DropDownStyle == ComboBoxStyle.DropDown ? _ui.Px(2) : 0;
            Input.Location = new Point(_ui.Px(11), (Height - Input.Height) / 2 + inset);
            // Clip the standard Windows border and arrow inside our rounded field.
            int right = Math.Max(SystemInformation.VerticalScrollBarWidth + 2, _ui.Px(22));
            Input.Region = new Region(new Rectangle(2, 2, Input.Width - 2 - right, Input.Height - 4));
        }

        private void DrawItem(object sender, DrawItemEventArgs e)
        {
            if (e.Index < 0) return;
            bool field = (e.State & DrawItemState.ComboBoxEdit) != 0;
            bool selected = !field && (e.State & DrawItemState.Selected) != 0;
            using (var brush = new SolidBrush(field ? _ui.Field : selected ? _ui.Blush : _ui.Surface))
                e.Graphics.FillRectangle(brush, e.Bounds);
            var bounds = Rectangle.Inflate(e.Bounds, -_ui.Px(field ? 2 : 9), 0);
            TextRenderer.DrawText(e.Graphics, Input.Items[e.Index].ToString(), Input.Font, bounds,
                selected ? _ui.Rose : _ui.Ink, TextFormatFlags.SingleLine | TextFormatFlags.VerticalCenter |
                TextFormatFlags.EndEllipsis | TextFormatFlags.NoPrefix | TextFormatFlags.NoPadding);
        }

        protected override void OnClick(EventArgs e)
        {
            base.OnClick(e);
            Input.Focus();
            Input.DroppedDown = !Input.DroppedDown;
        }

        protected override void OnPaint(PaintEventArgs e)
        {
            var g = e.Graphics;
            g.SmoothingMode = SmoothingMode.AntiAlias;
            Theme.Box(g, 1, 1, Width - 2, Height - 2, _ui.Px(11), _ui.Field,
                ContainsFocus ? Theme.Pink : _ui.Line);
            float x = Width - _ui.Px(21), y = Height / 2f, d = _ui.Px(5);
            using (var p = new Pen(_ui.Muted, _ui.Scale * 1.8f) { LineJoin = LineJoin.Round })
                g.DrawLines(p, new [] { new PointF(x - d, y - d / 2), new PointF(x, y + d / 2), new PointF(x + d, y - d / 2) });
        }
    }
}
