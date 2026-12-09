using System;
using System.Globalization;
using System.Windows;
using System.Windows.Media;
using System.Windows.Media.Animation;

namespace VocalRider.Controls
{
    /// <summary>
    /// Animated "console fader" showing the rider's live gain. The cap glides (eased) to each new
    /// value; the boost / cut limits are drawn as end stops so you can see how much travel is left.
    /// </summary>
    public sealed class GainFader : FrameworkElement
    {
        public static readonly DependencyProperty GainDbProperty = DependencyProperty.Register(
            nameof(GainDb), typeof(double), typeof(GainFader), new PropertyMetadata(0.0, OnGainChanged));

        private static readonly DependencyProperty DisplayGainProperty = DependencyProperty.Register(
            "DisplayGain", typeof(double), typeof(GainFader),
            new FrameworkPropertyMetadata(0.0, FrameworkPropertyMetadataOptions.AffectsRender));

        public static readonly DependencyProperty MaxBoostDbProperty = Register(nameof(MaxBoostDb), 6.0);
        public static readonly DependencyProperty MaxCutDbProperty = Register(nameof(MaxCutDb), 9.0);
        public static readonly DependencyProperty RangeDbProperty = Register(nameof(RangeDb), 24.0);
        public static readonly DependencyProperty ActiveProperty = DependencyProperty.Register(
            nameof(Active), typeof(bool), typeof(GainFader),
            new FrameworkPropertyMetadata(false, FrameworkPropertyMetadataOptions.AffectsRender));

        private static readonly Brush Track = Freeze(new SolidColorBrush(Color.FromRgb(0x1B, 0x21, 0x2D)));
        private static readonly Brush Boost = Freeze(new SolidColorBrush(Color.FromRgb(0x1F, 0xC8, 0x9A)));
        private static readonly Brush Cut = Freeze(new SolidColorBrush(Color.FromRgb(0xFF, 0x9F, 0x43)));
        private static readonly Brush Cap = Freeze(new LinearGradientBrush(Color.FromRgb(0xE9, 0xEE, 0xF5), Color.FromRgb(0x9A, 0xA5, 0xB5), 90));
        private static readonly Brush CapIdle = Freeze(new LinearGradientBrush(Color.FromRgb(0x8A, 0x93, 0xA3), Color.FromRgb(0x5A, 0x63, 0x73), 90));
        private static readonly Pen CapLine = Freeze(new Pen(new SolidColorBrush(Color.FromRgb(0x10, 0x14, 0x1C)), 2));
        private static readonly Pen TickPen = Freeze(new Pen(new SolidColorBrush(Color.FromArgb(0x55, 0xFF, 0xFF, 0xFF)), 1));
        private static readonly Pen StopPen = Freeze(new Pen(new SolidColorBrush(Color.FromRgb(0xFF, 0x5A, 0x5F)), 2));
        private static readonly Brush LabelBrush = Freeze(new SolidColorBrush(Color.FromArgb(0x90, 0xFF, 0xFF, 0xFF)));

        public double GainDb { get => (double)GetValue(GainDbProperty); set => SetValue(GainDbProperty, value); }
        public double MaxBoostDb { get => (double)GetValue(MaxBoostDbProperty); set => SetValue(MaxBoostDbProperty, value); }
        public double MaxCutDb { get => (double)GetValue(MaxCutDbProperty); set => SetValue(MaxCutDbProperty, value); }
        public double RangeDb { get => (double)GetValue(RangeDbProperty); set => SetValue(RangeDbProperty, value); }
        public bool Active { get => (bool)GetValue(ActiveProperty); set => SetValue(ActiveProperty, value); }

        private static DependencyProperty Register(string name, double def) =>
            DependencyProperty.Register(name, typeof(double), typeof(GainFader),
                new FrameworkPropertyMetadata(def, FrameworkPropertyMetadataOptions.AffectsRender));

        private static T Freeze<T>(T f) where T : Freezable { f.Freeze(); return f; }

        private static void OnGainChanged(DependencyObject d, DependencyPropertyChangedEventArgs e)
        {
            var f = (GainFader)d;
            var anim = new DoubleAnimation((double)e.NewValue, TimeSpan.FromMilliseconds(90))
            {
                EasingFunction = new QuadraticEase { EasingMode = EasingMode.EaseOut },
            };
            f.BeginAnimation(DisplayGainProperty, anim, HandoffBehavior.SnapshotAndReplace);
        }

        private double X(double db, double left, double width)
        {
            double r = Math.Max(1, RangeDb);
            return left + (Math.Clamp(db, -r, r) + r) / (2 * r) * width;
        }

        protected override void OnRender(DrawingContext dc)
        {
            double w = ActualWidth, h = ActualHeight;
            if (w < 40 || h < 20) return;
            const double pad = 14;
            double left = pad, width = w - 2 * pad;
            double trackY = h * 0.45, trackH = 8;
            dc.DrawRoundedRectangle(Track, null, new Rect(left, trackY - trackH / 2, width, trackH), 4, 4);

            double dpi = VisualTreeHelper.GetDpi(this).PixelsPerDip;
            double r = Math.Max(1, RangeDb);
            for (double db = -r; db <= r + 0.01; db += r / 4)
            {
                double x = X(db, left, width);
                dc.DrawLine(TickPen, new Point(x, trackY + 8), new Point(x, trackY + 13));
                var ft = new FormattedText((db > 0 ? "+" : "") + db.ToString("0", CultureInfo.InvariantCulture),
                    CultureInfo.InvariantCulture, FlowDirection.LeftToRight, new Typeface("Segoe UI"), 9, LabelBrush, dpi);
                dc.DrawText(ft, new Point(x - ft.Width / 2, trackY + 14));
            }

            // Travel limits.
            double xb = X(MaxBoostDb, left, width), xc = X(-MaxCutDb, left, width);
            dc.DrawLine(StopPen, new Point(xb, trackY - 10), new Point(xb, trackY + 6));
            dc.DrawLine(StopPen, new Point(xc, trackY - 10), new Point(xc, trackY + 6));

            double g = (double)GetValue(DisplayGainProperty);
            double x0 = X(0, left, width), xg = X(g, left, width);
            dc.DrawRoundedRectangle(g >= 0 ? Boost : Cut, null,
                new Rect(Math.Min(x0, xg), trackY - trackH / 2, Math.Abs(xg - x0), trackH), 3, 3);

            var capRect = new Rect(xg - 9, trackY - 16, 18, 32);
            dc.DrawRoundedRectangle(Active ? Cap : CapIdle, null, capRect, 3, 3);
            dc.DrawLine(CapLine, new Point(xg, capRect.Top + 5), new Point(xg, capRect.Bottom - 5));
        }
    }
}
