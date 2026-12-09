using VocalRider.Native;

namespace VocalRider.ViewModels
{
    public sealed class SourceOption
    {
        public SourceOption(string display, SourceType type, string deviceId, uint pid, string processName, string group)
        {
            Display = display;
            Type = type;
            DeviceId = deviceId;
            Pid = pid;
            ProcessName = processName;
            Group = group;
        }

        public string Display { get; }
        public SourceType Type { get; }
        public string DeviceId { get; }
        public uint Pid { get; }
        public string ProcessName { get; }
        public string Group { get; }

        public bool SameAs(SourceOption? o) =>
            o != null && o.Type == Type && o.DeviceId == DeviceId &&
            (Type != SourceType.Process || o.ProcessName == ProcessName);

        public override string ToString() => Display;
    }

    public sealed class OutputOption
    {
        public OutputOption(string display, string deviceId, bool isBluetooth)
        {
            Display = display;
            DeviceId = deviceId;
            IsBluetooth = isBluetooth;
        }

        public string Display { get; }
        public string DeviceId { get; }
        public bool IsBluetooth { get; }

        public override string ToString() => Display;
    }
}
