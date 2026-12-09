using System.Globalization;
using System.Windows;
using System.Windows.Controls;

namespace VocalRider.Controls
{
    public partial class LabeledSlider : UserControl
    {
        public static readonly DependencyProperty TitleProperty = DependencyProperty.Register(
            nameof(Title), typeof(string), typeof(LabeledSlider), new PropertyMetadata(""));
        public static readonly DependencyProperty HelpProperty = DependencyProperty.Register(
            nameof(Help), typeof(string), typeof(LabeledSlider), new PropertyMetadata(null));
        public static readonly DependencyProperty UnitProperty = DependencyProperty.Register(
            nameof(Unit), typeof(string), typeof(LabeledSlider), new PropertyMetadata("", OnDisplayChanged));
        public static readonly DependencyProperty FormatProperty = DependencyProperty.Register(
            nameof(Format), typeof(string), typeof(LabeledSlider), new PropertyMetadata("0.0", OnDisplayChanged));
        public static readonly DependencyProperty ShowSignProperty = DependencyProperty.Register(
            nameof(ShowSign), typeof(bool), typeof(LabeledSlider), new PropertyMetadata(false, OnDisplayChanged));
        public static readonly DependencyProperty ValueProperty = DependencyProperty.Register(
            nameof(Value), typeof(double), typeof(LabeledSlider),
            new FrameworkPropertyMetadata(0.0, FrameworkPropertyMetadataOptions.BindsTwoWayByDefault, OnDisplayChanged));
        public static readonly DependencyProperty MinimumProperty = DependencyProperty.Register(
            nameof(Minimum), typeof(double), typeof(LabeledSlider), new PropertyMetadata(0.0));
        public static readonly DependencyProperty MaximumProperty = DependencyProperty.Register(
            nameof(Maximum), typeof(double), typeof(LabeledSlider), new PropertyMetadata(1.0));
        public static readonly DependencyProperty StepProperty = DependencyProperty.Register(
            nameof(Step), typeof(double), typeof(LabeledSlider), new PropertyMetadata(0.5));

        public LabeledSlider()
        {
            InitializeComponent();
            UpdateText();
        }

        public string Title { get => (string)GetValue(TitleProperty); set => SetValue(TitleProperty, value); }
        public string? Help { get => (string?)GetValue(HelpProperty); set => SetValue(HelpProperty, value); }
        public string Unit { get => (string)GetValue(UnitProperty); set => SetValue(UnitProperty, value); }
        public string Format { get => (string)GetValue(FormatProperty); set => SetValue(FormatProperty, value); }
        public bool ShowSign { get => (bool)GetValue(ShowSignProperty); set => SetValue(ShowSignProperty, value); }
        public double Value { get => (double)GetValue(ValueProperty); set => SetValue(ValueProperty, value); }
        public double Minimum { get => (double)GetValue(MinimumProperty); set => SetValue(MinimumProperty, value); }
        public double Maximum { get => (double)GetValue(MaximumProperty); set => SetValue(MaximumProperty, value); }
        public double Step { get => (double)GetValue(StepProperty); set => SetValue(StepProperty, value); }

        private static void OnDisplayChanged(DependencyObject d, DependencyPropertyChangedEventArgs e) =>
            ((LabeledSlider)d).UpdateText();

        private void UpdateText()
        {
            if (ValueText == null) return;
            string v = Value.ToString(Format, CultureInfo.CurrentCulture);
            if (ShowSign && Value > 0) v = "+" + v;
            ValueText.Text = string.IsNullOrEmpty(Unit) ? v : v + " " + Unit;
        }
    }
}
