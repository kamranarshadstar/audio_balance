using System;
using System.Globalization;
using System.Windows;
using System.Windows.Media;

namespace VocalRider.Controls
{
    /// <summary>Vertical meter: bar = loudness (LUFS), thin line = peak (dBFS), optional target marker.</summary>
    public sealed class LevelMeter : FrameworkElement
    {
        public static readonly DependencyProperty LevelProperty = Register(nameof(Level), -120.0);
        public static readonly DependencyProperty PeakProperty = Register(nameof(Peak), -120.0);
        public static readonly DependencyProperty TargetProperty = Register(nameof(Target), double.NaN);
        public static readonly DependencyProperty MinDbProperty = Register(nameof(MinDb), -60.0);
        public static readonly DependencyProperty MaxDbProperty = Register(nameof(MaxDb), 0.0);
        public static readonly DependencyProperty BarBrushProperty = DependencyProperty.Register(
            nameof(BarBrush), typeof(Brush), typeof(LevelMeter),
            new FrameworkPropertyMetadata(null, FrameworkPropertyMetadataOptions.AffectsRender));

        private static readonly Brush Track = Freeze(new SolidColorBrush(Color.FromRgb(0x1B, 0x21, 0x2D)));
        private static readonly Pen TickPen = Freeze(new Pen(new SolidColorBrush(Color.FromArgb(0x40, 0xFF, 0xFF, 0xFF)), 1));
        private static readonly Pen PeakPen = Freeze(new Pen(Brushes.White, 2));
        private static readonly Pen TargetPen = Freeze(new Pen(new SolidColorBrush(Color.FromRgb(0xFF, 0xC8, 0x57)), 2) { DashStyle = DashStyles.Dash });
        private static readonly Brush DefaultBar = Freeze(new LinearGradientBrush(new GradientStopCollection
        {
            new GradientStop(Color.FromRgb(0x1F, 0xC8, 0x9A), 0.0),
            new GradientStop(Color.FromRgb(0x9B, 0xE1, 0x5D), 0.65),
            new GradientStop(Color.FromRgb(0xFF, 0xC8, 0x57), 0.85),
            new GradientStop(Color.FromRgb(0xFF, 0x5A, 0x5F), 1.0),
        }, new Point(0, 1), new Point(0, 0)));
        private static readonly Brush LabelBrush = Freeze(new SolidColorBrush(Color.FromArgb(0x90, 0xFF, 0xFF, 0xFF)));

        public double Level { get => (double)GetValue(LevelProperty); set => SetValue(LevelProperty, value); }
        public double Peak { get => (double)GetValue(PeakProperty); set => SetValue(PeakProperty, value); }
        public double Target { get => (double)GetValue(TargetProperty); set => SetValue(TargetProperty, value); }
        public double MinDb { get => (double)GetValue(MinDbProperty); set => SetValue(MinDbProperty, value); }
        public double MaxDb { get => (double)GetValue(MaxDbProperty); set => SetValue(MaxDbProperty, value); }
        public Brush? BarBrush { get => (Brush?)GetValue(BarBrushProperty); set => SetValue(BarBrushProperty, value); }

        private static DependencyProperty Register(string name, double def) =>
            DependencyProperty.Register(name, typeof(double), typeof(LevelMeter),
                new FrameworkPropertyMetadata(def, FrameworkPropertyMetadataOptions.AffectsRender));

        private static T Freeze<T>(T f) where T : Freezable { f.Freeze(); return f; }

        private double Y(double db, double h)
        {
            double t = (Math.Clamp(db, MinDb, MaxDb) - MinDb) / (MaxDb - MinDb);
            return h - t * h;
        }

        protected override void OnRender(DrawingContext dc)
        {
            const double scaleW = 22;
            double w = Math.Max(0, ActualWidth - scaleW), h = ActualHeight;
            if (w <= 0 || h <= 0) return;
            var bar = new Rect(scaleW, 0, w, h);
            dc.DrawRoundedRectangle(Track, null, bar, 3, 3);

            double dpi = VisualTreeHelper.GetDpi(this).PixelsPerDip;
            for (double db = MaxDb; db >= MinDb; db -= 10)
            {
                double y = Y(db, h);
                dc.DrawLine(TickPen, new Point(scaleW, y), new Point(scaleW + w, y));
                var ft = new FormattedText(db.ToString("0", CultureInfo.InvariantCulture), CultureInfo.InvariantCulture,
                    FlowDirection.LeftToRight, new Typeface("Segoe UI"), 9, LabelBrush, dpi);
                dc.DrawText(ft, new Point(scaleW - ft.Width - 3, Math.Clamp(y - ft.Height / 2, 0, h - ft.Height)));
            }

            if (Level > MinDb)
            {
                double y = Y(Level, h);
                dc.PushClip(new RectangleGeometry(bar, 3, 3));
                dc.DrawRectangle(BarBrush ?? DefaultBar, null, new Rect(scaleW, y, w, h - y));
                dc.Pop();
            }
            if (Peak > MinDb)
            {
                double y = Y(Peak, h);
                dc.DrawLine(PeakPen, new Point(scaleW + 1, y), new Point(scaleW + w - 1, y));
            }
            if (!double.IsNaN(Target))
            {
                double y = Y(Target, h);
                dc.DrawLine(TargetPen, new Point(scaleW - 4, y), new Point(scaleW + w + 2, y));
            }
        }
    }
}
