# Architecture

## Tech stack and rationale

| Layer | Choice | Why |
|---|---|---|
| Audio I/O | **WASAPI** shared mode, event-driven (C++) | Built into Windows 10/11. Supports loopback capture, per-process loopback (`VAD\Process_Loopback`, Win10 2004+) and every render endpoint, Bluetooth included. No drivers needed. |
| DSP | Header-only **C++17**, no dependencies | Deterministic real-time behaviour with no GC pauses. Portable, so it can be unit-tested on any OS. |
| Engine boundary | **C API DLL** (`vocalrider_engine.dll`) | Stable ABI. The UI never touches audio threads, and other front-ends can reuse it. |
| UI | **WPF on .NET 8** (self-contained) | Native look, mature data binding and custom rendering for the meters. NotifyIcon for the tray. |
| Installer | **Inno Setup 6** | Small, scriptable and CI-friendly. Creates Start-menu and desktop shortcuts and an optional autostart entry. |

## Threads

```
UI thread (WPF)          supervisor thread               capture thread (MMCSS)        render thread (MMCSS)
───────────────          ─────────────────               ──────────────────────        ─────────────────────
set params  ──atomics──────────────────────────────────►  snapshot per packet           reads BUFFER_MS / TEST_TONE
set source/output ─mutex+event─► open/close/restart       WASAPI GetBuffer              WASAPI GetBuffer
poll status (30 Hz) ◄─atomics──  device notifications     toStereo → Processor          AdaptiveResampler ← ring
                                 fallback / retry         ring.write (lock-free SPSC)   test tone → fromStereo
```

**Real-time rules.** These are followed by `captureLoop`, `renderLoop` and everything they call:

* No allocation. `Processor::prepare`, `StereoRingBuffer::prepare` and `AdaptiveResampler::prepare` allocate, but only on the supervisor thread while the audio threads are stopped.
* No locks. Parameters are `std::atomic<float>` and are snapshotted once per packet. Meters are relaxed atomics. The ring buffer is a single-producer/single-consumer queue built on acquire/release indices.
* No I/O and no blocking calls other than the WASAPI wait.
* FTZ/DAZ is enabled on both threads to avoid denormal CPU spikes. Both threads register with MMCSS as "Pro Audio".
* Bad input is cleaned at the door: NaN and absurd samples from misbehaving drivers become 0.

## Engine supervisor and recovery

The supervisor thread owns the streams. It wakes on configuration changes, on device notifications (`IMMNotificationClient`), on errors reported by the audio threads, and every 250 ms. It then does the following:

| Situation | What happens |
|---|---|
| `AUDCLNT_E_DEVICE_INVALIDATED` (unplugged, BT disconnect, format or sample-rate change, HFP↔A2DP switch) | The audio thread reports the error and exits. The supervisor closes everything and reopens the streams, reading the new format. If the rate is unchanged, the fader position is kept. |
| Render device stops signalling (sleeping BT device or a driver hang) for 2 s | Treated the same way as an invalidated device. |
| "Default device" selected and the Windows default changes | The streams are reopened on the new default. |
| The selected output is missing at start or after a reconnect | The default device is used instead (and flagged in the UI). The supervisor checks every 2 s and moves back when the chosen device returns. |
| Source missing | State shows "waiting for device". The supervisor retries every second, and immediately when Windows reports a new device. |
| Source loopback device == output device | Refused with an explanation, because this would be a feedback loop. |

## Built-in routing: attenuate and compensate (`engine/src/win/SessionMuter.cpp`)

Process loopback captures an app's audio **after** its session mute but **before** the endpoint mix. Muting the original therefore would also mute the capture. Session *volume*, however, is applied as an exact linear gain that the capture sees too. The CI probe verifies this from 1.0 down to 1e-6, within 0.01 dB. So:

1. The supervisor (every 200 ms, and immediately when a new session appears via `IAudioSessionNotification`) sets each captured session's volume to `userLevel × 1e-5`, i.e. −100 dB, which is inaudible. The user level and session identifier are written to `%LOCALAPPDATA%\VocalRider\attenuated-sessions.txt` first.
2. The new volume reaches the capture about 40 ms after the call. The capture thread therefore multiplies by 1e5 only for packets whose QPC timestamp is at least 150 ms after the first attenuation, and packets before that pass unchanged. A packet that would exceed +12 dBFS after compensation (an un-attenuated session caught mid-transition) is zeroed instead of blasted.
3. Restore happens on stop, on source change, on toggle off, when no output has been available for 3 s, on exit, at the next start after a crash (`recoverFromPreviousRun`), and on uninstall (`VocalRider.exe --restore-audio`). Recovery only touches sessions still at ≤ saved level × 1e-5, so a level the user has changed since is respected.

## DSP chain (`engine/src/dsp`)

### 1. Vocal / backing estimation: `VocalSeparator.h`

Lead vocals are nearly always panned centre and are coherent between L and R. Backing instruments, reverbs and stereo synths are spread out or decorrelated. For each STFT bin (N = 512 at 44.1/48 kHz, hop N/4, sqrt-Hann windows), the separator computes the smoothed similarity from Avendano & Jot:

```
ψ(k) = 2·|S_LR(k)| / (S_LL(k) + S_RR(k))        S = 40 ms recursive cross/auto spectra
```

ψ is close to 1 for centred, coherent content and close to 0 for one-sided or decorrelated content. A soft-threshold mask is formed as smoothstep((ψ−θ)/(1−θ)), where θ is set by the *vocal isolation strictness* control. The mask is restricted to the vocal band (≈150 Hz–8 kHz with tapered edges) and smoothed per bin with a fast attack and slower release, which suppresses musical noise. Both channels share a single complex FFT, packed as L + iR.

* **V** (vocal estimate) = mask × spectrum, resynthesised by overlap-add.
* **B** (backing) = delayed dry − V. So **V + B equals the input exactly**: the separator can never colour the sound, it only decides what gets ridden.
* Latency is N samples (10.7 ms at 48 kHz). The unit tests check that the dry path is an exact delay and that a unity mask reconstructs the input perfectly.

Mono content such as podcasts gives ψ = 1, so V becomes the band-limited signal. That is the right behaviour for speech.

### 2. Loudness detection: `Loudness.h`

V, B and the full mix are each run through **ITU-R BS.1770 K-weighting** (computed for any sample rate; the test checks a 997 Hz 0 dBFS tone reads −3.01 LUFS). Power is accumulated in 10 ms blocks and averaged over a sliding window: 400 ms by default, which is the same as EBU "momentary" loudness. The window length is the *Smoothness* control. Because the readings are true LUFS, a target of −18 LUFS means what a broadcast meter would show.

### 3. Gain rider: `GainRider.h`

The rider runs every 10 ms:

```
vocal present  = vocal > gate  AND  vocal > mix − 18 dB    (rejects separator leakage)
desired (static)   = target − vocal
desired (relative) = (backing + offset) − vocal            (holds if there is no backing)
desired = clamp(desired, −maxCut, +maxBoost)
if vocal present and |desired − aim| > tolerance:  aim = desired     (dead-band: no hunting)
gain += clamp((aim − gain)·(1 − e^(−dt/120 ms)), ±speed·dt)          (smooth hand + max fader speed)
```

When the vocal is absent, the aim is frozen and the fader **holds**. Gain is interpolated linearly per sample across each block, so it never produces zipper noise.

### 4. Applying the gain: `Processor.h`

The detector reads the audio before the look-ahead delay (0–50 ms), so the fader moves *just before* a phrase arrives.

* Static mode: `y = g · D`. The whole mix is levelled, keyed from the vocal.
* Relative mode: `y = B + g · V`. Only the vocal moves relative to the music.

Switching modes, bypass and mute all crossfade over 30 ms. Bypass outputs the delayed dry signal, so latency stays constant and toggling never clicks.

### 5. Look-ahead limiter: `Limiter.h`

The limiter takes the required gain per sample (`ceiling / peak`), applies a sliding-window minimum (monotonic deque, length L+1), then exponential release, then a box filter of length L. The audio is delayed by L (2 ms). Every hold value in the box window already contains the peak, so the smoothed gain is guaranteed to be at or below the required gain when that peak leaves the delay line. This gives no overshoot and no clicks, and a final clamp absorbs float rounding. The limiter always runs, so latency is constant; when it is "off", its gain is simply forced to 1.

### 6. Clock bridging: `AdaptiveResampler.h` and `RingBuffer.h`

The capture and render devices run on independent clocks. Bluetooth headsets are especially far apart and often use 16/32/44.1/48 kHz. The render thread pulls from the ring through a 32-tap Kaiser-windowed-sinc polyphase resampler (256 phases, linearly interpolated, with an anti-alias cutoff for downsampling). A PI controller adjusts the ratio by up to ±1 % to keep the ring fill at the *Buffer* setting, so drift is absorbed with no periodic dropouts. If the ring runs dry, the output goes silent until the ring re-primes, which avoids crackle. If the ring overfills after a stall, the excess is discarded instantly.

## Latency budget (48 kHz, default settings)

| Stage | ms |
|---|---|
| Capture period (½ buffer, average) | ~5 |
| Separator (N = 512) | 10.7 |
| Look-ahead (default) | 10 |
| Limiter | 2 |
| Jitter buffer (*Buffer* setting) | 30 |
| Render buffer + device | 10–20 wired, 100–250 Bluetooth (codec) |

The UI shows a live estimate of the total. For lowest latency on wired outputs, set look-ahead to 0–5 ms and the buffer to 10–15 ms.

## C API

See [`engine/include/vgr/vgr_api.h`](../engine/include/vgr/vgr_api.h). Parameter ids and struct layouts are mirrored in `app/VocalRider/Native/EngineNative.cs`. Bump `VGR_API_VERSION` whenever either changes; the app refuses to start against a mismatched DLL.
