using System.Collections.Generic;

namespace VocalRider.Models
{
    public sealed record Preset(
        string Name,
        string Description,
        int Mode,
        float TargetLufs,
        float RelativeOffsetDb,
        float MaxBoostDb,
        float MaxCutDb,
        float SpeedDbPerSec,
        float WindowMs,
        float GateLufs,
        float ToleranceDb,
        float Separation,
        float LookaheadMs,
        float LimiterCeilingDb,
        float BufferMs)
    {
        public const string CustomName = "Custom";

        public static readonly IReadOnlyList<Preset> BuiltIn = new[]
        {
            new Preset("Karaoke / Sing-Along",
                "Rides the lead vocal against the backing track so it stays on top of the music.",
                Mode: 1, TargetLufs: -18, RelativeOffsetDb: 4, MaxBoostDb: 9, MaxCutDb: 6, SpeedDbPerSec: 8,
                WindowMs: 350, GateLufs: -50, ToleranceDb: 0.5f, Separation: 0.6f, LookaheadMs: 10,
                LimiterCeilingDb: -1, BufferMs: 30),
            new Preset("Podcast / Speech",
                "Levels talkers to a steady loudness; fast enough to catch quiet and loud guests.",
                Mode: 0, TargetLufs: -18, RelativeOffsetDb: 3, MaxBoostDb: 12, MaxCutDb: 12, SpeedDbPerSec: 10,
                WindowMs: 300, GateLufs: -55, ToleranceDb: 0.5f, Separation: 0.3f, LookaheadMs: 15,
                LimiterCeilingDb: -1, BufferMs: 30),
            new Preset("Live Streams & Videos",
                "Gentle, slow riding for mixed content: dialogue, music and game audio.",
                Mode: 0, TargetLufs: -20, RelativeOffsetDb: 3, MaxBoostDb: 8, MaxCutDb: 10, SpeedDbPerSec: 5,
                WindowMs: 600, GateLufs: -50, ToleranceDb: 1.0f, Separation: 0.5f, LookaheadMs: 10,
                LimiterCeilingDb: -1, BufferMs: 30),
            new Preset("Bluetooth Headphones",
                "Extra headroom and a larger jitter buffer for wireless links.",
                Mode: 0, TargetLufs: -18, RelativeOffsetDb: 3, MaxBoostDb: 8, MaxCutDb: 10, SpeedDbPerSec: 6,
                WindowMs: 450, GateLufs: -50, ToleranceDb: 0.75f, Separation: 0.5f, LookaheadMs: 10,
                LimiterCeilingDb: -2, BufferMs: 80),
        };

        public void ApplyTo(RiderSettings s)
        {
            s.Preset = Name;
            s.Mode = Mode;
            s.TargetLufs = TargetLufs;
            s.RelativeOffsetDb = RelativeOffsetDb;
            s.MaxBoostDb = MaxBoostDb;
            s.MaxCutDb = MaxCutDb;
            s.SpeedDbPerSec = SpeedDbPerSec;
            s.WindowMs = WindowMs;
            s.GateLufs = GateLufs;
            s.ToleranceDb = ToleranceDb;
            s.Separation = Separation;
            s.LookaheadMs = LookaheadMs;
            s.LimiterOn = true;
            s.LimiterCeilingDb = LimiterCeilingDb;
            s.BufferMs = BufferMs;
        }
    }
}
