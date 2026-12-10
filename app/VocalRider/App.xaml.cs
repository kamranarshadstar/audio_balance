using System;
using System.Drawing;
using System.IO;
using System.Threading;
using System.Windows;
using System.Windows.Interop;
using VocalRider.Models;
using VocalRider.Native;
using VocalRider.Services;
using VocalRider.ViewModels;

namespace VocalRider
{
    public partial class App : Application
    {
        private const string MutexName = "VocalRider.SingleInstance.7F3A";
        private const string ShowEventName = "VocalRider.Show.7F3A";

        private Mutex? _mutex;
        private EventWaitHandle? _showEvent;
        private AudioEngine? _engine;
        private MainViewModel? _vm;
        private TrayIcon? _tray;
        private MainWindow? _window;

        protected override async void OnStartup(StartupEventArgs e)
        {
            base.OnStartup(e);

            // Used by the uninstaller: give every app its own sound back, then quit.
            if (Array.Exists(e.Args, a => string.Equals(a, "--restore-audio", StringComparison.OrdinalIgnoreCase)))
            {
                try { EngineNative.vgr_restore_muted_sessions(); } catch (Exception) { }
                Shutdown();
                return;
            }

            // Single instance: a second launch just brings the running window forward.
            _mutex = new Mutex(true, MutexName, out bool first);
            if (!first)
            {
                try { EventWaitHandle.OpenExisting(ShowEventName).Set(); } catch (Exception) { }
                Shutdown();
                return;
            }
            _showEvent = new EventWaitHandle(false, EventResetMode.AutoReset, ShowEventName);
            var waiter = new Thread(() =>
            {
                while (_showEvent.WaitOne())
                    Dispatcher.InvokeAsync(() => _window?.ShowFromTray());
            }) { IsBackground = true, Name = "single-instance" };
            waiter.Start();

            try
            {
                _engine = new AudioEngine();
            }
            catch (Exception ex) when (ex is DllNotFoundException or EntryPointNotFoundException or BadImageFormatException or InvalidOperationException)
            {
                MessageBox.Show("The audio engine (vocalrider_engine.dll) could not be loaded.\n\n" + ex.Message +
                                "\n\nPlease reinstall VocalRider.", "VocalRider", MessageBoxButton.OK, MessageBoxImage.Error);
                Shutdown(1);
                return;
            }

            var settings = RiderSettings.Load();
            _vm = new MainViewModel(_engine, settings);
            _window = new MainWindow(_vm);
            _window.ExitRequested += (_, _) => Shutdown();

            _tray = new TrayIcon(LoadIcon());
            _tray.ShowRequested += (_, _) => _window.ShowFromTray();
            _tray.PowerToggled += (_, _) => _vm.IsPowered = !_vm.IsPowered;
            _tray.BypassToggled += (_, _) => _vm.Bypass = !_vm.Bypass;
            _tray.MuteToggled += (_, _) => _vm.Mute = !_vm.Mute;
            _tray.ExitRequested += (_, _) => _window.ExitApp();
            _vm.TransportChanged += (_, _) => _tray.Update(_vm.IsPowered, _vm.Bypass, _vm.Mute);

            // Create the HWND now so global hotkeys work even when starting hidden in the tray.
            new WindowInteropHelper(_window).EnsureHandle();
            bool startHidden = Array.Exists(e.Args, a => string.Equals(a, "--tray", StringComparison.OrdinalIgnoreCase));
            if (!startHidden) _window.Show();

            await _vm.InitializeAsync();
            _tray.Update(_vm.IsPowered, _vm.Bypass, _vm.Mute);
            if (!_window.HotkeysOk)
                _tray.ShowBalloon("VocalRider", "Ctrl+Alt+B / Ctrl+Alt+M are used by another app; use the tray menu instead.");
        }

        private static Icon LoadIcon()
        {
            var info = GetResourceStream(new Uri("pack://application:,,,/Assets/VocalRider.ico"));
            if (info == null) return SystemIcons.Application;
            using Stream s = info.Stream;
            return new Icon(s, 32, 32);
        }

        protected override void OnExit(ExitEventArgs e)
        {
            _vm?.Dispose();
            _tray?.Dispose();
            _engine?.Dispose();
            _mutex?.Dispose();
            base.OnExit(e);
        }
    }
}
