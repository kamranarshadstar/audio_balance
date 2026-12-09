using System;
using System.Collections.Generic;

namespace VocalRider.Native
{
    public sealed record AudioDevice(string Id, string Name, bool IsDefault, bool IsBluetooth);

    public sealed record AudioProcess(uint Pid, string Name, bool Active);

    /// <summary>Managed owner of the native engine. All calls are cheap and non-blocking except
    /// enumeration (a few ms of COM work), which callers may run off the UI thread.</summary>
    public sealed class AudioEngine : IDisposable
    {
        private IntPtr _handle;

        public AudioEngine()
        {
            int version = EngineNative.vgr_api_version();
            if (version != EngineNative.ApiVersion)
                throw new InvalidOperationException($"vocalrider_engine.dll API version {version}, expected {EngineNative.ApiVersion}.");
            _handle = EngineNative.vgr_create();
            if (_handle == IntPtr.Zero) throw new InvalidOperationException("Could not create the audio engine.");
        }

        public IReadOnlyList<AudioDevice> GetDevices(bool capture)
        {
            var buf = new VgrDeviceInfo[64];
            int n = EngineNative.vgr_enum_devices(Handle, capture ? 1 : 0, buf, buf.Length);
            var list = new List<AudioDevice>();
            for (int i = 0; i < n; i++)
                list.Add(new AudioDevice(buf[i].Id, buf[i].Name, buf[i].IsDefault != 0, buf[i].IsBluetooth != 0));
            return list;
        }

        public IReadOnlyList<AudioProcess> GetAudioProcesses()
        {
            var buf = new VgrProcessInfo[128];
            int n = EngineNative.vgr_enum_processes(Handle, buf, buf.Length);
            var list = new List<AudioProcess>();
            for (int i = 0; i < n; i++) list.Add(new AudioProcess(buf[i].Pid, buf[i].Name, buf[i].Active != 0));
            return list;
        }

        public void SetSource(SourceType type, string? deviceId, uint pid) =>
            EngineNative.vgr_set_source(Handle, (int)type, deviceId ?? string.Empty, pid);

        public void SetOutput(string? deviceId) => EngineNative.vgr_set_output(Handle, deviceId ?? string.Empty);

        public void Start() => EngineNative.vgr_start(Handle);

        public void Stop() => EngineNative.vgr_stop(Handle);

        public void Set(Param p, float value) => EngineNative.vgr_set_param(Handle, (int)p, value);

        public void Set(Param p, bool value) => Set(p, value ? 1f : 0f);

        public float Get(Param p) => EngineNative.vgr_get_param(Handle, (int)p);

        public VgrStatus GetStatus()
        {
            var s = new VgrStatus { Message = string.Empty, OutputName = string.Empty };
            EngineNative.vgr_get_status(Handle, ref s);
            return s;
        }

        private IntPtr Handle => _handle != IntPtr.Zero ? _handle : throw new ObjectDisposedException(nameof(AudioEngine));

        public void Dispose()
        {
            if (_handle == IntPtr.Zero) return;
            EngineNative.vgr_stop(_handle);
            EngineNative.vgr_destroy(_handle);
            _handle = IntPtr.Zero;
        }
    }
}
