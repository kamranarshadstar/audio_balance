using System;
using System.IO;
using System.Text.Json;

namespace VocalRider.Models
{
    /// <summary>Everything the user can tune. Persisted as JSON in %APPDATA%\VocalRider.</summary>
    public sealed class RiderSettings
    {
        // Routing
        public int SourceType { get; set; } = 3; // all system audio except VocalRider
        public string SourceDeviceId { get; set; } = string.Empty;
        public string SourceProcessName { get; set; } = string.Empty;
        public string OutputDeviceId { get; set; } = string.Empty;
        public bool MuteOriginal { get; set; } = true;

        // Rider
        public string Preset { get; set; } = "Live Streams & Videos";
        public int Mode { get; set; } = 0;
        public float TargetLufs { get; set; } = -18f;
        public float RelativeOffsetDb { get; set; } = 3f;
        public float MaxBoostDb { get; set; } = 6f;
        public float MaxCutDb { get; set; } = 9f;
        public float SpeedDbPerSec { get; set; } = 6f;
        public float WindowMs { get; set; } = 400f;
        public float GateLufs { get; set; } = -50f;
        public float ToleranceDb { get; set; } = 0.5f;
        public float Separation { get; set; } = 0.5f;
        public float LookaheadMs { get; set; } = 10f;
        public bool LimiterOn { get; set; } = true;
        public float LimiterCeilingDb { get; set; } = -1f;
        public float OutputGainDb { get; set; } = 0f;
        public float BufferMs { get; set; } = 30f;

        // App behaviour
        public bool StartOnLaunch { get; set; } = true;
        public bool MinimizeToTray { get; set; } = true;
        public bool CloseToTray { get; set; } = true;

        private static string Folder =>
            Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.ApplicationData), "VocalRider");

        private static string FilePath => Path.Combine(Folder, "settings.json");

        public static RiderSettings Load()
        {
            try
            {
                if (File.Exists(FilePath))
                    return JsonSerializer.Deserialize<RiderSettings>(File.ReadAllText(FilePath)) ?? new RiderSettings();
            }
            catch (Exception)
            {
                // Corrupt or incompatible file: start fresh rather than refusing to launch.
            }
            return new RiderSettings();
        }

        public void Save()
        {
            try
            {
                Directory.CreateDirectory(Folder);
                string tmp = FilePath + ".tmp";
                File.WriteAllText(tmp, JsonSerializer.Serialize(this, new JsonSerializerOptions { WriteIndented = true }));
                File.Move(tmp, FilePath, overwrite: true);
            }
            catch (Exception)
            {
                // Settings are best effort; never crash the UI over them.
            }
        }
    }
}
