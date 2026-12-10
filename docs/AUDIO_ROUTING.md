# Audio routing

**No extra software is needed.** VocalRider captures audio directly from Windows apps, turns their original sound down to inaudible while it runs, and plays the processed version on the output you choose. Stopping or quitting VocalRider gives every app its own sound back.

Requirements: Windows 10 version 2004 (May 2020 update) or newer, or Windows 11.

## Everyday setup

1. **Audio source:** `All system audio (recommended)`. To process only one program, pick `App: <name>` instead; apps currently making sound show "(playing)". Press **Refresh** if your app isn't listed yet.
2. **Output device:** your speakers, headphones, USB DAC or Bluetooth device. "Default playback device" follows whatever Windows currently uses.
3. Leave **Hear only the processed sound** switched on.
4. Press **Processing** (top right) if it isn't already on.

That is all.

### What happens behind the scenes

VocalRider:

1. captures the chosen apps (or all apps except itself) with Windows per-app loopback capture;
2. turns each of those apps down to **0.001 %** of its own volume (−100 dB) in the Windows **Volume mixer**. At that level the original sound is completely inaudible on your speakers;
3. multiplies the captured audio back up by exactly the same amount. The switch happens at the exact moment the volume change takes effect, so nothing jumps. Windows applies app volume as an exact multiplication, which VocalRider's automated tests verify, so the processed audio is identical to the original;
4. plays the processed audio as VocalRider's own sound.

While it runs you'll see those apps' sliders at (almost) zero in *Settings → System → Sound → Volume mixer*. That is expected. The status bar shows how many apps are being silenced. If you or an app changes an app's volume while VocalRider runs, VocalRider adopts that as the app's new volume and restores it later.

The original volume comes back automatically in all of these cases:

| When | How |
|---|---|
| You switch processing off, switch the toggle off, or change the source | Restored immediately |
| You quit VocalRider (tray → Exit) | Restored before exit |
| VocalRider crashes or the PC loses power | Restored the next time VocalRider starts |
| You uninstall VocalRider | The uninstaller restores everything |
| The output device disappears (e.g. Bluetooth headset off) | VocalRider switches to the default device. If no output is available for 3 seconds it restores the apps, so you are never left in silence |

An app's **mute** setting is never touched. An app you had muted yourself stays muted, and it is also silent to VocalRider.

## Bluetooth output

* Choose the device's **stereo** entry, e.g. "Headphones (WH-1000XM5)". Avoid the "**Hands-Free**" entry: it is a low-quality mono telephone link. Opening a microphone on the headset also switches it into that mode.
* Load the **Bluetooth Headphones** preset, or set **Buffer** to 60–120 ms and the limiter ceiling to −2 dBFS. The bigger buffer absorbs radio hiccups, and the lower ceiling avoids codec clipping.
* Bluetooth adds its own 100–250 ms of delay, which no software can remove. When watching video, use your player's audio-delay setting if lips look out of sync.
* **Disconnects are handled automatically.** If the headset turns off, VocalRider plays on the default device and shows "selected output unavailable". When the headset reconnects, it moves back within about 2 seconds. Sample-rate or profile changes simply reopen the stream; no restart is needed.
* **Crackles?** Raise **Buffer** in 20 ms steps. If you can, keep Wi-Fi on 5 GHz, because 2.4 GHz Wi-Fi competes with Bluetooth.

## Advanced sources

These are in the source list under "Advanced". You don't normally need them.

| Source | Use it when |
|---|---|
| `Advanced · Input: <device>` | Processing a microphone, a line-in or capture card, or a virtual cable you already use |
| `Advanced · Loopback: <device>` | You deliberately play apps on a second device (e.g. HDMI monitor) and want VocalRider to take its mix and play it elsewhere. The output must be a different device; using the same device would loop back on itself and is refused. "Hear only the processed sound" does not apply here. |

## Troubleshooting

| Symptom | Fix |
|---|---|
| I hear the audio twice / a phasey doubled sound | "Hear only the processed sound" is off, or an Advanced source is selected. Use `All system audio` or `App:` with the switch on. |
| An app stayed very quiet after VocalRider closed | Start VocalRider once (it restores leftovers automatically), run `VocalRider.exe --restore-audio`, or raise the app's slider in *Volume mixer*. |
| Meters don't move | Nothing is playing yet, or the chosen `App:` isn't the process that makes sound. Browsers use helper processes, so pick `All system audio` or the entry marked "(playing)". |
| "per-application capture needs Windows 10 version 2004 or newer" | Update Windows. Older versions can still use the Advanced sources. |
| "access denied" on an input device | *Settings → Privacy & security → Microphone → Let desktop apps access your microphone*. |
| Dropouts counter rising | Raise **Buffer**, close CPU-heavy apps, and use the "Best performance" power mode on laptops. |
