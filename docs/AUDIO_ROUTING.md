# Audio routing

VocalRider **listens** to a source and **plays** the processed result on an output device. To hear *only* the processed audio, the source audio must not also play straight to that same output. Pick the setup below that fits.

## Source types

| Source in the dropdown | What it captures | Notes |
|---|---|---|
| `Input: CABLE Output` (any recording device) | Everything sent to a virtual cable, or a mic/line input | **Recommended.** Clean routing, and you only hear the processed signal. |
| `App: <name>` | One application and its child processes | Windows 10 2004+. The app keeps playing on its own device as well. |
| `Loopback: <device>` | Everything playing on that playback device | The output must be a *different* device; the same device would create a feedback loop and is refused. |
| `All system audio except VocalRider` | Everything except VocalRider's own output | Windows 10 2004+. Quick to test, but you will also hear the original on that device unless it is routed elsewhere. |

## Setup A: virtual cable (recommended)

1. Install **VB-CABLE** (free) from vb-audio.com and reboot if asked.
2. Send the audio to the cable:
   * **All apps:** *Settings → System → Sound → Output*, then choose **CABLE Input**.
   * **One app only:** *Settings → System → Sound → Volume mixer* (Windows 11) or *App volume and device preferences* (Windows 10). Set that app's output to **CABLE Input**.
3. In VocalRider:
   * **Audio source:** `Input: CABLE Output (VB-Audio Virtual Cable)`
   * **Output device:** your real speakers, headphones or Bluetooth device. Do **not** choose "Default playback device" if the Windows default is now the cable.
4. Turn on **Test tone** for a moment. You should hear a beep alternating left and right on the real device.

The **Output** meter should now move when the app plays, and the **Vocal** meter should light up when someone sings or speaks.

## Setup B: no extra software (two playback devices)

If you have two outputs, for example HDMI monitor speakers and headphones:

1. Set the app (or the system default) to output to the device you are **not** listening on (turn its physical speakers off or down).
2. VocalRider source: `Loopback: <that device>`. Output: the device you are listening on.

## Setup C: one application

1. Source: `App: spotify.exe` (or a browser, VLC, ...). Apps currently making sound are marked "(playing)". Press **Refresh** if your app is not listed yet.
2. Route that same app to an unused device or to the virtual cable (see Setup A, step 2, "One app only"), so its unprocessed sound does not reach your ears.

## Bluetooth output

* Choose the device's **stereo / A2DP** entry, for example "Headphones (WH-1000XM5)". Avoid the "**Hands-Free**" entry: it is a low-quality mono telephony link, and selecting it, or opening a mic on the headset, switches the headset out of stereo mode.
* Load the **Bluetooth Headphones** preset, or set **Buffer** to 60–120 ms and the limiter ceiling to −2 dBFS. The larger buffer absorbs radio jitter, and the lower ceiling leaves headroom for the codec (SBC and AAC can clip near 0 dBFS).
* Bluetooth adds its own 100–250 ms of codec latency, which no software can remove. If you are watching video, use your player's audio-delay setting to resync.
* **Disconnects and sleep are handled automatically.** If the headset turns off, VocalRider switches to the default output and shows "selected output unavailable". When the headset reconnects, it moves back to it within about 2 seconds. A sample-rate change (for example when the headset switches profile) reopens the stream at the new rate with no crash and no restart needed.
* **Crackles?** Raise **Buffer** in 20 ms steps. Check that Wi-Fi is on 5 GHz (2.4 GHz Wi-Fi competes with Bluetooth), and keep the headset within line of sight.

## Troubleshooting

| Symptom | Fix |
|---|---|
| "Source and output are the same device (feedback loop)" | Use a virtual cable or a different output (Setups A and B). |
| Hearing the audio twice or a phasey "doubled" sound | The original is still playing on your listening device. Route it to the cable or another device. |
| Meters do not move | Nothing is playing to the selected source. Loopback produces no data while a device is silent. Press **Refresh**, then check the source app's output device. |
| "access denied" on an input device | Windows privacy settings: *Settings → Privacy & security → Microphone → Let desktop apps access your microphone*. |
| `App:` sources fail | Per-app capture needs Windows 10 version 2004 (build 19041) or newer. Use Setup A instead. |
| Dropouts counter rising | Raise **Buffer**. Close CPU-heavy apps. On laptops, use the "Best performance" power mode. |
