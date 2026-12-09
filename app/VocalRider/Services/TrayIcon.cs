using System;
using System.Drawing;
using WinForms = System.Windows.Forms;

namespace VocalRider.Services
{
    /// <summary>Notification-area icon with quick Bypass / Mute / Power toggles.</summary>
    public sealed class TrayIcon : IDisposable
    {
        private readonly WinForms.NotifyIcon _icon;
        private readonly WinForms.ToolStripMenuItem _power, _bypass, _mute;

        public event EventHandler? ShowRequested;
        public event EventHandler? PowerToggled;
        public event EventHandler? BypassToggled;
        public event EventHandler? MuteToggled;
        public event EventHandler? ExitRequested;

        public TrayIcon(Icon icon)
        {
            _power = new WinForms.ToolStripMenuItem("Processing on", null, (_, _) => PowerToggled?.Invoke(this, EventArgs.Empty));
            _bypass = new WinForms.ToolStripMenuItem("Bypass\tCtrl+Alt+B", null, (_, _) => BypassToggled?.Invoke(this, EventArgs.Empty));
            _mute = new WinForms.ToolStripMenuItem("Mute\tCtrl+Alt+M", null, (_, _) => MuteToggled?.Invoke(this, EventArgs.Empty));
            var menu = new WinForms.ContextMenuStrip();
            menu.Items.Add(new WinForms.ToolStripMenuItem("Open VocalRider", null, (_, _) => ShowRequested?.Invoke(this, EventArgs.Empty))
            {
                Font = new Font(WinForms.Control.DefaultFont, FontStyle.Bold),
            });
            menu.Items.Add(new WinForms.ToolStripSeparator());
            menu.Items.Add(_power);
            menu.Items.Add(_bypass);
            menu.Items.Add(_mute);
            menu.Items.Add(new WinForms.ToolStripSeparator());
            menu.Items.Add(new WinForms.ToolStripMenuItem("Exit", null, (_, _) => ExitRequested?.Invoke(this, EventArgs.Empty)));

            _icon = new WinForms.NotifyIcon
            {
                Icon = icon,
                Text = "VocalRider",
                ContextMenuStrip = menu,
                Visible = true,
            };
            _icon.DoubleClick += (_, _) => ShowRequested?.Invoke(this, EventArgs.Empty);
        }

        public void Update(bool powered, bool bypass, bool mute)
        {
            _power.Checked = powered;
            _bypass.Checked = bypass;
            _mute.Checked = mute;
            string state = !powered ? "off" : mute ? "muted" : bypass ? "bypassed" : "riding";
            _icon.Text = "VocalRider – " + state;
        }

        public void ShowBalloon(string title, string text) =>
            _icon.ShowBalloonTip(2500, title, text, WinForms.ToolTipIcon.Info);

        public void Dispose()
        {
            _icon.Visible = false;
            _icon.Dispose();
        }
    }
}
