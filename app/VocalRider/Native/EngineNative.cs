using System;
using System.Runtime.InteropServices;

namespace VocalRider.Native
{
    // Mirrors engine/include/vgr/vgr_api.h. Keep the ids and struct layouts in sync.
    public enum Param
    {
        Mode = 0,
        TargetLufs = 1,
        RelativeOffsetDb = 2,
        MaxBoostDb = 3,
        MaxCutDb = 4,
        SpeedDbPerSec = 5,
        WindowMs = 6,
        GateLufs = 7,
        ToleranceDb = 8,
        Separation = 9,
        LookaheadMs = 10,
        LimiterOn = 11,
        LimiterCeilingDb = 12,
        OutputGainDb = 13,
        Bypass = 14,
        Mute = 15,
        TestTone = 16,
        BufferMs = 17,
        MuteOriginal = 18,
    }

    public enum SourceType
    {
        RenderLoopback = 0,
        CaptureDevice = 1,
        Process = 2,
        SystemExcludeSelf = 3,
    }

    public enum EngineState
    {
        Stopped = 0,
        Starting = 1,
        Running = 2,
        WaitingForDevice = 3,
        Error = 4,
    }

    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
    internal struct VgrDeviceInfo
    {
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 256)] public string Id;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 256)] public string Name;
        public int IsDefault;
        public int IsBluetooth;
    }

    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
    internal struct VgrProcessInfo
    {
        public uint Pid;
        public int Active;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 256)] public string Name;
    }

    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
    public struct VgrStatus
    {
        public int State;
        public int UsingFallbackOutput;
        public int VocalActive;
        public float InPeakDb;
        public float InLufs;
        public float VocalLufs;
        public float BackingLufs;
        public float OutPeakDb;
        public float OutLufs;
        public float GainDb;
        public float LimiterGrDb;
        public float LatencyMs;
        public uint CaptureRate;
        public uint RenderRate;
        public uint Underruns;
        public uint Overruns;
        public uint Restarts;
        public uint DeviceListVersion;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 256)] public string Message;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 256)] public string OutputName;
        public int MutedSessions;
    }

    internal static class EngineNative
    {
        private const string Dll = "vocalrider_engine.dll";
        public const int ApiVersion = 2;

        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        public static extern int vgr_api_version();

        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        public static extern IntPtr vgr_create();

        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        public static extern void vgr_destroy(IntPtr e);

        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        public static extern int vgr_enum_devices(IntPtr e, int flow, [In, Out] VgrDeviceInfo[] items, int max);

        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        public static extern int vgr_enum_processes(IntPtr e, [In, Out] VgrProcessInfo[] items, int max);

        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl, CharSet = CharSet.Unicode)]
        public static extern int vgr_set_source(IntPtr e, int type, string deviceId, uint pid);

        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl, CharSet = CharSet.Unicode)]
        public static extern int vgr_set_output(IntPtr e, string deviceId);

        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        public static extern int vgr_start(IntPtr e);

        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        public static extern void vgr_stop(IntPtr e);

        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        public static extern void vgr_set_param(IntPtr e, int id, float value);

        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        public static extern float vgr_get_param(IntPtr e, int id);

        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        public static extern void vgr_get_status(IntPtr e, ref VgrStatus status);

        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        public static extern int vgr_restore_muted_sessions();
    }
}
