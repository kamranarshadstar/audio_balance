using System;
using System.Collections.Generic;
using System.Collections.ObjectModel;
using System.Linq;
using System.Runtime.CompilerServices;
using System.Threading.Tasks;
using System.Windows.Input;
using System.Windows.Threading;
using VocalRider.Models;
using VocalRider.Native;

namespace VocalRider.ViewModels
{
    public sealed class MainViewModel : ObservableObject, IDisposable
    {
        private readonly AudioEngine _engine;
        private readonly RiderSettings _s;
        private readonly DispatcherTimer _meterTimer;
        private readonly DispatcherTimer _saveTimer;
        private readonly DispatcherTimer _refreshTimer;
        private bool _applyingPreset;
        private bool _suppressRouting;
        private bool _refreshing;
        private uint _seenDeviceVersion;

        public MainViewModel(AudioEngine engine, RiderSettings settings)
        {
            _engine = engine;
            _s = settings;

            PresetNames = new ObservableCollection<string>(Preset.BuiltIn.Select(p => p.Name).Append(Preset.CustomName));
            _selectedPreset = PresetNames.Contains(_s.Preset) ? _s.Preset : Preset.CustomName;

            RefreshDevicesCommand = new RelayCommand(() => _ = RefreshDevicesAsync());
            TogglePowerCommand = new RelayCommand(() => IsPowered = !IsPowered);
            ToggleBypassCommand = new RelayCommand(() => Bypass = !Bypass);
            ToggleMuteCommand = new RelayCommand(() => Mute = !Mute);
            ResetPresetCommand = new RelayCommand(() =>
            {
                string name = SelectedPreset == Preset.CustomName ? Preset.BuiltIn[2].Name : SelectedPreset;
                SelectedPreset = Preset.CustomName;
                SelectedPreset = name;
            });

            _saveTimer = new DispatcherTimer { Interval = TimeSpan.FromMilliseconds(600) };
            _saveTimer.Tick += (_, _) => { _saveTimer.Stop(); _s.Save(); };
            _refreshTimer = new DispatcherTimer { Interval = TimeSpan.FromMilliseconds(900) };
            _refreshTimer.Tick += (_, _) => { _refreshTimer.Stop(); _ = RefreshDevicesAsync(); };
            _meterTimer = new DispatcherTimer(DispatcherPriority.Render) { Interval = TimeSpan.FromMilliseconds(33) };
            _meterTimer.Tick += (_, _) => Tick();

            PushAllParams();
        }

        // ---------------------------------------------------------------- lifecycle
        public async Task InitializeAsync()
        {
            await RefreshDevicesAsync();
            _meterTimer.Start();
            if (_s.StartOnLaunch) IsPowered = true;
        }

        public void Dispose()
        {
            _meterTimer.Stop();
            _saveTimer.Stop();
            _s.Save();
        }

        public RiderSettings Settings => _s;

        // ---------------------------------------------------------------- routing
        public ObservableCollection<SourceOption> Sources { get; } = new();
        public ObservableCollection<OutputOption> Outputs { get; } = new();

        private SourceOption? _selectedSource;
        public SourceOption? SelectedSource
        {
            get => _selectedSource;
            set
            {
                if (!SetField(ref _selectedSource, value) || value == null || _suppressRouting) return;
                ApplySource(value);
                _s.SourceType = (int)value.Type;
                _s.SourceDeviceId = value.DeviceId;
                _s.SourceProcessName = value.ProcessName;
                OnPropertyChanged(nameof(CanMuteOriginal));
                ScheduleSave();
            }
        }

        private OutputOption? _selectedOutput;
        public OutputOption? SelectedOutput
        {
            get => _selectedOutput;
            set
            {
                if (!SetField(ref _selectedOutput, value) || value == null || _suppressRouting) return;
                _engine.SetOutput(value.DeviceId);
                _s.OutputDeviceId = value.DeviceId;
                OnPropertyChanged(nameof(IsBluetoothOutput));
                ScheduleSave();
            }
        }

        public bool IsBluetoothOutput => SelectedOutput?.IsBluetooth == true;

        /// <summary>Silencing the original works for app / all-system sources (captured before the mixer).</summary>
        public bool CanMuteOriginal => SelectedSource?.Type is SourceType.Process or SourceType.SystemExcludeSelf;

        public bool MuteOriginal
        {
            get => _s.MuteOriginal;
            set
            {
                _s.MuteOriginal = value;
                _engine.Set(Param.MuteOriginal, value);
                OnPropertyChanged();
                ScheduleSave();
            }
        }

        private void ApplySource(SourceOption o) => _engine.SetSource(o.Type, o.DeviceId, o.Pid);

        public async Task RefreshDevicesAsync()
        {
            if (_refreshing) return;
            _refreshing = true;
            try
            {
                var (render, capture, apps) = await Task.Run(() =>
                    (_engine.GetDevices(false), _engine.GetDevices(true), _engine.GetAudioProcesses()));

                var sources = new List<SourceOption>
                {
                    new("All system audio  (recommended)", SourceType.SystemExcludeSelf, "", 0, "", "System"),
                };
                sources.AddRange(apps.Select(a => new SourceOption(
                    $"App: {a.Name}{(a.Active ? "  (playing)" : "")}", SourceType.Process, "", a.Pid, a.Name, "Applications")));
                sources.Add(new("Advanced · Loopback: default playback device", SourceType.RenderLoopback, "", 0, "", "Playback loopback"));
                sources.AddRange(render.Select(d => new SourceOption("Advanced · Loopback: " + d.Name, SourceType.RenderLoopback, d.Id, 0, "", "Playback loopback")));
                sources.AddRange(capture.Select(d => new SourceOption("Advanced · Input: " + d.Name, SourceType.CaptureDevice, d.Id, 0, "", "Recording devices")));

                var outputs = new List<OutputOption> { new("Default playback device (follows Windows)", "", false) };
                outputs.AddRange(render.Select(d => new OutputOption(
                    d.Name + (d.IsBluetooth ? "  [Bluetooth]" : "") + (d.IsDefault ? "  (current default)" : ""), d.Id, d.IsBluetooth)));

                _suppressRouting = true;
                var prevSource = _selectedSource;
                Sources.Clear();
                foreach (var o in sources) Sources.Add(o);
                Outputs.Clear();
                foreach (var o in outputs) Outputs.Add(o);

                // Re-select from the previous selection, else from saved settings.
                SourceOption? src = prevSource != null ? Sources.FirstOrDefault(prevSource.SameAs) : null;
                src ??= Sources.FirstOrDefault(o => (int)o.Type == _s.SourceType && o.DeviceId == _s.SourceDeviceId &&
                                                    (o.Type != SourceType.Process || o.ProcessName == _s.SourceProcessName));
                src ??= Sources[0];
                OutputOption? outp = Outputs.FirstOrDefault(o => o.DeviceId == _s.OutputDeviceId) ?? Outputs[0];
                _selectedSource = src;
                _selectedOutput = outp;
                _suppressRouting = false;
                OnPropertyChanged(nameof(SelectedSource));
                OnPropertyChanged(nameof(CanMuteOriginal));
                OnPropertyChanged(nameof(SelectedOutput));
                OnPropertyChanged(nameof(IsBluetoothOutput));

                // Push routing (a process may have a new PID after restarting).
                if (prevSource == null || prevSource.Pid != src.Pid || !src.SameAs(prevSource)) ApplySource(src);
                if (prevSource == null) _engine.SetOutput(outp.DeviceId);
            }
            catch (Exception ex)
            {
                StatusText = "Device enumeration failed: " + ex.Message;
            }
            finally
            {
                _suppressRouting = false;
                _refreshing = false;
            }
        }

        // ---------------------------------------------------------------- transport
        private bool _isPowered;
        public bool IsPowered
        {
            get => _isPowered;
            set
            {
                if (!SetField(ref _isPowered, value)) return;
                if (value) _engine.Start(); else _engine.Stop();
                TransportChanged?.Invoke(this, EventArgs.Empty);
            }
        }

        private bool _bypass;
        public bool Bypass
        {
            get => _bypass;
            set { if (SetField(ref _bypass, value)) { _engine.Set(Param.Bypass, value); TransportChanged?.Invoke(this, EventArgs.Empty); } }
        }

        private bool _mute;
        public bool Mute
        {
            get => _mute;
            set { if (SetField(ref _mute, value)) { _engine.Set(Param.Mute, value); TransportChanged?.Invoke(this, EventArgs.Empty); } }
        }

        private bool _testTone;
        public bool TestTone
        {
            get => _testTone;
            set { if (SetField(ref _testTone, value)) _engine.Set(Param.TestTone, value); }
        }

        public ICommand RefreshDevicesCommand { get; }
        public ICommand TogglePowerCommand { get; }
        public ICommand ToggleBypassCommand { get; }
        public ICommand ToggleMuteCommand { get; }
        public ICommand ResetPresetCommand { get; }

        // ---------------------------------------------------------------- presets
        public ObservableCollection<string> PresetNames { get; }

        private string _selectedPreset;
        public string SelectedPreset
        {
            get => _selectedPreset;
            set
            {
                if (!SetField(ref _selectedPreset, value)) return;
                var preset = Preset.BuiltIn.FirstOrDefault(p => p.Name == value);
                if (preset != null)
                {
                    _applyingPreset = true;
                    preset.ApplyTo(_s);
                    PushAllParams();
                    RaiseAllParams();
                    _applyingPreset = false;
                }
                _s.Preset = value;
                OnPropertyChanged(nameof(PresetDescription));
                ScheduleSave();
            }
        }

        public string PresetDescription =>
            Preset.BuiltIn.FirstOrDefault(p => p.Name == SelectedPreset)?.Description ?? "Your own settings.";

        // ---------------------------------------------------------------- parameters
        public bool IsRelativeMode
        {
            get => _s.Mode == 1;
            set { _s.Mode = value ? 1 : 0; ParamChanged(Param.Mode, _s.Mode); OnPropertyChanged(nameof(IsStaticMode)); }
        }

        public bool IsStaticMode
        {
            get => _s.Mode == 0;
            set => IsRelativeMode = !value;
        }

        public float TargetLufs { get => _s.TargetLufs; set { _s.TargetLufs = value; ParamChanged(Param.TargetLufs, value); } }
        public float RelativeOffsetDb { get => _s.RelativeOffsetDb; set { _s.RelativeOffsetDb = value; ParamChanged(Param.RelativeOffsetDb, value); } }
        public float MaxBoostDb { get => _s.MaxBoostDb; set { _s.MaxBoostDb = value; ParamChanged(Param.MaxBoostDb, value); } }
        public float MaxCutDb { get => _s.MaxCutDb; set { _s.MaxCutDb = value; ParamChanged(Param.MaxCutDb, value); } }
        public float SpeedDbPerSec { get => _s.SpeedDbPerSec; set { _s.SpeedDbPerSec = value; ParamChanged(Param.SpeedDbPerSec, value); } }
        public float WindowMs { get => _s.WindowMs; set { _s.WindowMs = value; ParamChanged(Param.WindowMs, value); } }
        public float GateLufs { get => _s.GateLufs; set { _s.GateLufs = value; ParamChanged(Param.GateLufs, value); } }
        public float ToleranceDb { get => _s.ToleranceDb; set { _s.ToleranceDb = value; ParamChanged(Param.ToleranceDb, value); } }
        public float Separation { get => _s.Separation; set { _s.Separation = value; ParamChanged(Param.Separation, value); } }
        public float LookaheadMs { get => _s.LookaheadMs; set { _s.LookaheadMs = value; ParamChanged(Param.LookaheadMs, value); } }
        public bool LimiterOn { get => _s.LimiterOn; set { _s.LimiterOn = value; ParamChanged(Param.LimiterOn, value ? 1 : 0); } }
        public float LimiterCeilingDb { get => _s.LimiterCeilingDb; set { _s.LimiterCeilingDb = value; ParamChanged(Param.LimiterCeilingDb, value); } }
        public float OutputGainDb { get => _s.OutputGainDb; set { _s.OutputGainDb = value; ParamChanged(Param.OutputGainDb, value, markCustom: false); } }
        public float BufferMs { get => _s.BufferMs; set { _s.BufferMs = value; ParamChanged(Param.BufferMs, value); } }

        public bool StartOnLaunch { get => _s.StartOnLaunch; set { _s.StartOnLaunch = value; OnPropertyChanged(); ScheduleSave(); } }
        public bool MinimizeToTray { get => _s.MinimizeToTray; set { _s.MinimizeToTray = value; OnPropertyChanged(); ScheduleSave(); } }
        public bool CloseToTray { get => _s.CloseToTray; set { _s.CloseToTray = value; OnPropertyChanged(); ScheduleSave(); } }

        private void ParamChanged(Param p, float value, bool markCustom = true, [CallerMemberName] string? name = null)
        {
            _engine.Set(p, value);
            OnPropertyChanged(name);
            if (markCustom && !_applyingPreset && _selectedPreset != Preset.CustomName)
            {
                _selectedPreset = Preset.CustomName;
                _s.Preset = Preset.CustomName;
                OnPropertyChanged(nameof(SelectedPreset));
                OnPropertyChanged(nameof(PresetDescription));
            }
            ScheduleSave();
        }

        private void PushAllParams()
        {
            _engine.Set(Param.Mode, _s.Mode);
            _engine.Set(Param.TargetLufs, _s.TargetLufs);
            _engine.Set(Param.RelativeOffsetDb, _s.RelativeOffsetDb);
            _engine.Set(Param.MaxBoostDb, _s.MaxBoostDb);
            _engine.Set(Param.MaxCutDb, _s.MaxCutDb);
            _engine.Set(Param.SpeedDbPerSec, _s.SpeedDbPerSec);
            _engine.Set(Param.WindowMs, _s.WindowMs);
            _engine.Set(Param.GateLufs, _s.GateLufs);
            _engine.Set(Param.ToleranceDb, _s.ToleranceDb);
            _engine.Set(Param.Separation, _s.Separation);
            _engine.Set(Param.LookaheadMs, _s.LookaheadMs);
            _engine.Set(Param.LimiterOn, _s.LimiterOn);
            _engine.Set(Param.LimiterCeilingDb, _s.LimiterCeilingDb);
            _engine.Set(Param.OutputGainDb, _s.OutputGainDb);
            _engine.Set(Param.BufferMs, _s.BufferMs);
            _engine.Set(Param.MuteOriginal, _s.MuteOriginal);
        }

        private void RaiseAllParams()
        {
            foreach (var n in new[]
                     {
                         nameof(IsRelativeMode), nameof(IsStaticMode), nameof(TargetLufs), nameof(RelativeOffsetDb),
                         nameof(MaxBoostDb), nameof(MaxCutDb), nameof(SpeedDbPerSec), nameof(WindowMs), nameof(GateLufs),
                         nameof(ToleranceDb), nameof(Separation), nameof(LookaheadMs), nameof(LimiterOn),
                         nameof(LimiterCeilingDb), nameof(OutputGainDb), nameof(BufferMs),
                     })
                OnPropertyChanged(n);
        }

        private void ScheduleSave()
        {
            _saveTimer.Stop();
            _saveTimer.Start();
        }

        // ---------------------------------------------------------------- live meters
        private double _vocalLufs = -120, _backingLufs = -120, _inputLufs = -120, _outputLufs = -120;
        private double _inputPeak = -120, _outputPeak = -120, _gainDb, _limiterGr;
        private bool _vocalActive;
        private string _statusText = "Starting...";
        private string _latencyText = "";
        private string _stateLabel = "Stopped";
        private bool _hasProblem;

        public double VocalLufs { get => _vocalLufs; private set => SetField(ref _vocalLufs, value); }
        public double BackingLufs { get => _backingLufs; private set => SetField(ref _backingLufs, value); }
        public double InputLufs { get => _inputLufs; private set => SetField(ref _inputLufs, value); }
        public double OutputLufs { get => _outputLufs; private set => SetField(ref _outputLufs, value); }
        public double InputPeak { get => _inputPeak; private set => SetField(ref _inputPeak, value); }
        public double OutputPeak { get => _outputPeak; private set => SetField(ref _outputPeak, value); }
        public double GainDb { get => _gainDb; private set { if (SetField(ref _gainDb, value)) OnPropertyChanged(nameof(GainText)); } }
        public string GainText => $"{_gainDb:+0.0;-0.0;0.0} dB";
        public double LimiterGr { get => _limiterGr; private set { if (SetField(ref _limiterGr, value)) OnPropertyChanged(nameof(LimiterText)); } }
        public string LimiterText => _limiterGr > 0.05 ? $"-{_limiterGr:0.0} dB" : "0.0 dB";
        public bool VocalActive { get => _vocalActive; private set => SetField(ref _vocalActive, value); }
        public string StatusText { get => _statusText; private set => SetField(ref _statusText, value); }
        public string LatencyText { get => _latencyText; private set => SetField(ref _latencyText, value); }
        public string StateLabel { get => _stateLabel; private set => SetField(ref _stateLabel, value); }
        public bool HasProblem { get => _hasProblem; private set => SetField(ref _hasProblem, value); }

        /// <summary>Raised (UI thread) whenever bypass/mute/power change, so the tray menu can follow.</summary>
        public event EventHandler? TransportChanged;

        private void Tick()
        {
            VgrStatus st;
            try { st = _engine.GetStatus(); }
            catch (ObjectDisposedException) { return; }

            var state = (EngineState)st.State;
            bool running = state == EngineState.Running;
            // Gentle visual smoothing on top of the engine's own ballistics.
            VocalLufs = running ? Smooth(_vocalLufs, st.VocalLufs) : -120;
            BackingLufs = running ? Smooth(_backingLufs, st.BackingLufs) : -120;
            InputLufs = running ? Smooth(_inputLufs, st.InLufs) : -120;
            OutputLufs = running ? Smooth(_outputLufs, st.OutLufs) : -120;
            InputPeak = running ? st.InPeakDb : -120;
            OutputPeak = running ? st.OutPeakDb : -120;
            GainDb = Math.Round(st.GainDb, 1);
            LimiterGr = running ? Math.Round(st.LimiterGrDb, 1) : 0;
            VocalActive = running && st.VocalActive != 0;

            StateLabel = state switch
            {
                EngineState.Running => Bypass ? "Bypassed" : (Mute ? "Muted" : "Riding"),
                EngineState.Starting => "Starting",
                EngineState.WaitingForDevice => "Waiting for device",
                EngineState.Error => "Error",
                _ => "Stopped",
            };
            HasProblem = state is EngineState.WaitingForDevice or EngineState.Error || st.UsingFallbackOutput != 0;
            StatusText = st.Message + (running && st.MutedSessions > 0
                ? $" · original sound of {st.MutedSessions} app(s) silenced while VocalRider plays the processed version"
                : "");
            LatencyText = running
                ? $"{st.CaptureRate / 1000.0:0.#} kHz → {st.RenderRate / 1000.0:0.#} kHz · ~{st.LatencyMs:0} ms latency · " +
                  $"out: {st.OutputName}" + (st.Underruns > 0 ? $" · dropouts {st.Underruns}" : "") +
                  (st.Restarts > 0 ? $" · reconnects {st.Restarts}" : "")
                : "";

            if (st.DeviceListVersion != _seenDeviceVersion)
            {
                _seenDeviceVersion = st.DeviceListVersion;
                _refreshTimer.Stop();
                _refreshTimer.Start(); // debounce bursts of Windows device notifications
            }
        }

        private static double Smooth(double current, double target) =>
            current < -100 || target < -100 ? target : current + 0.5 * (target - current);
    }
}
