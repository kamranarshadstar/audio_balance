# VocalRider: real-time vocal gain rider and audio router for Windows

VocalRider captures Windows audio as it plays, from the whole system, one app, or any recording device. It rides the vocal level the way a mixing engineer rides a fader, then plays the result on the output device you choose: speakers, headphones, a USB DAC, or Bluetooth.

* **Static target mode.** Keeps vocals (speech or singing) at a steady loudness, for example -18 LUFS.
* **Relative mode.** Keeps the vocal a set number of dB above the backing music. It rides **only the vocal**, not the whole mix.
* **Fader-like behaviour.** The fader has travel limits (max boost and max cut), a top speed in dB/s, a dead-band, look-ahead, and a silence hold. Pauses and room noise are never pulled up.
* **Safety limiter.** A look-ahead brickwall limiter that cannot overshoot, which is useful on Bluetooth and laptop speakers.
* **Robust routing.** Any capture rate works with any output rate (for example 44.1 → 48 kHz, or 48 kHz → a 16 kHz headset), using drift-corrected resampling. When a device is unplugged, sleeps or changes format, the app reconnects automatically. If the Bluetooth headset you chose drops, it falls back to the default device and switches back when the headset returns.
* **UI.** Dark WPF UI with live meters (input, vocal, backing, output), an animated gain fader, presets, a tray icon, and global hotkeys (Ctrl+Alt+B bypass, Ctrl+Alt+M mute).

```
 App / system audio ──► WASAPI capture ──► Vocal separator ──► Loudness detector ──► Gain rider
  (loopback, app,       (MMCSS thread)     (STFT centre/      (K-weighted,          (slew-limited
   or input device)                         coherence mask)    sliding window)        "fader")
                                                 │                                       │
                                                 └──► look-ahead delay ──► apply gain ◄──┘
                                                                              │
                         WASAPI render ◄── adaptive resampler ◄── ring ◄── limiter
                         (any device incl. Bluetooth)
```

## Quick start (users)

Nothing else to install: no virtual cables, no drivers.

1. Run `VocalRider-Setup-1.0.0.exe`. It is self-contained and needs Windows 10 version 2004 or newer, or Windows 11.
2. Set **Audio source** to `All system audio (recommended)`, or to `App: <name>` to process just one program.
3. Set **Output device** to your speakers, headphones or Bluetooth device.
4. Leave **Hear only the processed sound** on. VocalRider turns the original app audio down to inaudible (−100 dB) in the Windows volume mixer and compensates exactly inside its engine, so you hear only the processed version. It restores each app's volume when you stop or exit. It does the same after a crash and when you uninstall. See [docs/AUDIO_ROUTING.md](docs/AUDIO_ROUTING.md).
5. Pick a preset (*Karaoke / Sing-Along*, *Podcast / Speech*, *Live Streams & Videos*, *Bluetooth Headphones*), then fine-tune it ([docs/TUNING.md](docs/TUNING.md)).

## Building from source

Requirements (Windows 10/11 x64):

| Tool | Version | Install |
|---|---|---|
| Visual Studio 2022 Build Tools (C++ workload) | 17.x | `winget install Microsoft.VisualStudio.2022.BuildTools` |
| CMake | ≥ 3.20 | ships with VS, or `winget install Kitware.CMake` |
| .NET SDK | 8.0 | `winget install Microsoft.DotNet.SDK.8` |
| Inno Setup (optional, for the installer) | 6.x | `winget install JRSoftware.InnoSetup` |

```powershell
./build.ps1
```

The script:

1. Builds `vocalrider_engine.dll` with CMake and MSVC. The C/C++ runtime is linked statically, so the VC++ redistributable is not needed.
2. Runs the DSP unit tests (`ctest`).
3. Publishes the WPF app as self-contained win-x64 into `dist\`.
4. Compiles `installer\Output\VocalRider-Setup-1.0.0.exe`, if Inno Setup is installed.

Use `./build.ps1 -SkipInstaller` to stop at `dist\`. CI does the same on every push (`.github/workflows/windows.yml`) and uploads the installer and a portable zip as build artifacts.

### Developing the DSP on any OS

The DSP core (`engine/src/dsp`) is portable, header-only C++17. It has unit tests and an offline WAV processor, so you can tune it on Linux or macOS:

```bash
cmake -S engine -B build -DCMAKE_BUILD_TYPE=Release && cmake --build build -j
ctest --test-dir build --output-on-failure
./build/vgr_offline song.wav out.wav --mode relative --offset 4 --trace gain.csv
```

## Repository layout

```
engine/
  include/vgr/vgr_api.h     C API exported by the engine DLL (consumed by the UI via P/Invoke)
  src/dsp/                  portable real-time DSP: separator, loudness, rider, limiter, resampler, ring buffer
  src/win/                  WASAPI capture/render, process loopback, device enumeration, supervisor engine
  tests/test_dsp.cpp        unit tests (FFT, perfect reconstruction, BS.1770, rider, limiter, resampler, ...)
  tools/vgr_offline.cpp     run the DSP chain over WAV files
app/VocalRider/             WPF (.NET 8) desktop app: MVVM, custom meter/fader controls, tray, hotkeys
installer/VocalRider.iss    Inno Setup installer script
docs/                       architecture, audio routing (incl. Bluetooth), tuning guide
build.ps1                   one-shot Windows build
```

## Documentation

* [Architecture & DSP design](docs/ARCHITECTURE.md)
* [Audio routing: built-in app capture, Bluetooth, troubleshooting](docs/AUDIO_ROUTING.md)
* [Tuning the gain rider](docs/TUNING.md)
