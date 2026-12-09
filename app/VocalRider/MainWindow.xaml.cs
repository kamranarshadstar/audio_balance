using System;
using System.ComponentModel;
using System.Windows;
using System.Windows.Interop;
using VocalRider.Services;
using VocalRider.ViewModels;

namespace VocalRider
{
    public partial class MainWindow : Window
    {
        private readonly MainViewModel _vm;
        private HotkeyManager? _hotkeys;
        private bool _exiting;

        public MainWindow(MainViewModel vm)
        {
            InitializeComponent();
            _vm = vm;
            DataContext = vm;
            SourceInitialized += OnSourceInitialized;
            StateChanged += OnStateChanged;
            Activated += (_, _) => _ = _vm.RefreshDevicesAsync(); // apps may have started playing meanwhile
        }

        /// <summary>Raised when the user picks Exit from the tray or closes with close-to-tray disabled.</summary>
        public event EventHandler? ExitRequested;

        public bool HotkeysOk { get; private set; } = true;

        private void OnSourceInitialized(object? sender, EventArgs e)
        {
            var hwnd = new WindowInteropHelper(this).Handle;
            _hotkeys = new HotkeyManager(hwnd);
            const uint vkB = 0x42, vkM = 0x4D;
            HotkeysOk &= _hotkeys.Register(HotkeyManager.ModControl | HotkeyManager.ModAlt, vkB, () => _vm.Bypass = !_vm.Bypass);
            HotkeysOk &= _hotkeys.Register(HotkeyManager.ModControl | HotkeyManager.ModAlt, vkM, () => _vm.Mute = !_vm.Mute);
        }

        private void OnStateChanged(object? sender, EventArgs e)
        {
            if (WindowState == WindowState.Minimized && _vm.MinimizeToTray) Hide();
        }

        public void ShowFromTray()
        {
            Show();
            if (WindowState == WindowState.Minimized) WindowState = WindowState.Normal;
            Activate();
        }

        public void ExitApp()
        {
            _exiting = true;
            Close();
        }

        protected override void OnClosing(CancelEventArgs e)
        {
            if (!_exiting && _vm.CloseToTray)
            {
                e.Cancel = true;
                Hide();
                return;
            }
            base.OnClosing(e);
        }

        protected override void OnClosed(EventArgs e)
        {
            _hotkeys?.Dispose();
            base.OnClosed(e);
            ExitRequested?.Invoke(this, EventArgs.Empty);
        }
    }
}
