using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;
using System.Windows.Interop;

namespace VocalRider.Services
{
    /// <summary>System-wide hotkeys (work while minimized to the tray) via RegisterHotKey.</summary>
    public sealed class HotkeyManager : IDisposable
    {
        public const uint ModAlt = 0x0001, ModControl = 0x0002, ModShift = 0x0004, ModNoRepeat = 0x4000;
        private const int WmHotkey = 0x0312;

        private readonly HwndSource _source;
        private readonly Dictionary<int, Action> _actions = new();
        private int _nextId = 0xB000;

        public HotkeyManager(IntPtr hwnd)
        {
            _source = HwndSource.FromHwnd(hwnd) ?? throw new InvalidOperationException("No HwndSource");
            _source.AddHook(Hook);
        }

        /// <returns>false if another application already owns the combination.</returns>
        public bool Register(uint modifiers, uint virtualKey, Action action)
        {
            int id = _nextId++;
            if (!RegisterHotKey(_source.Handle, id, modifiers | ModNoRepeat, virtualKey)) return false;
            _actions[id] = action;
            return true;
        }

        private IntPtr Hook(IntPtr hwnd, int msg, IntPtr wParam, IntPtr lParam, ref bool handled)
        {
            if (msg == WmHotkey && _actions.TryGetValue(wParam.ToInt32(), out var action))
            {
                action();
                handled = true;
            }
            return IntPtr.Zero;
        }

        public void Dispose()
        {
            foreach (int id in _actions.Keys) UnregisterHotKey(_source.Handle, id);
            _actions.Clear();
            _source.RemoveHook(Hook);
        }

        [DllImport("user32.dll", SetLastError = true)]
        private static extern bool RegisterHotKey(IntPtr hWnd, int id, uint fsModifiers, uint vk);

        [DllImport("user32.dll", SetLastError = true)]
        private static extern bool UnregisterHotKey(IntPtr hWnd, int id);
    }
}
