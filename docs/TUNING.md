# Tuning the gain rider

Imagine an engineer with a hand on the vocal fader. The settings describe how that engineer works: which level they aim for, how far the fader may travel, how fast they move it, and when they leave it alone.

## Controls

| Control | Range | Default | What it does | Turn it up when… / down when… |
|---|---|---|---|---|
| **Riding mode** | Static / Relative | Static | *Static:* keep the vocal at a fixed loudness (the whole mix is levelled). *Relative:* keep the vocal a fixed number of dB above the music, so only the vocal moves. | Use Relative for music and karaoke, where the vocal gets buried. Use Static for speech, streams and mixed content. |
| **Target vocal level** | −40…−6 LUFS | −18 | Static-mode target, measured like a broadcast loudness meter (BS.1770, momentary). | Raise if everything sounds quiet. −16 is loud and phone-like; −23 is broadcast-quiet. |
| **Vocal above backing** | −12…+12 dB | +3 | Relative-mode offset. | +4…+6 for karaoke and lyrics intelligibility; 0…+2 for a natural pop balance. |
| **Max boost** | 0…24 dB | 6 | Most the fader may push up. | Raise for very uneven sources such as podcasts with a quiet guest. Lower if breaths or hiss come up. |
| **Max cut** | 0…24 dB | 9 | Most the fader may pull down. | Raise for content with shouting or sudden loud parts. |
| **Fader speed** | 0.5…60 dB/s | 6 | Top travel speed. | 3–8 sounds like a human engineer. 10–20 catches individual words. Above 30 starts to sound like a compressor. |
| **Smoothness** (detector window) | 50…3000 ms | 400 | Length of the loudness measurement. | Longer gives phrase-level riding that ignores single loud syllables. Shorter gives faster, word-level riding. |
| **Noise floor / silence threshold** | −90…−20 LUFS | −50 | Below this the vocal counts as absent and the fader **holds still**. | Raise it (−45…−40) if room noise or music bleed makes the fader creep up during pauses. Lower it for very quiet, clean sources. |
| **Tolerance** (dead-band) | 0…3 dB | 0.5 | Errors smaller than this are ignored. | Raise if the fader "hunts" (constantly makes tiny moves). |
| **Vocal isolation strictness** | 0…1 | 0.5 | How centred and coherent content must be to count as vocal. | Raise for wide mixes where guitars and keys read as vocal. Lower for narrow or near-mono mixes and live recordings. |
| **Look-ahead** | 0…50 ms | 10 | The detector hears this much ahead, so the fader moves just before a phrase starts. | Raise to 20–30 ms for speech (fewer clipped first syllables). Use 0–5 ms for lowest latency. |
| **Safety limiter / ceiling** | −12…0 dBFS | on, −1 | Look-ahead brickwall at the very end. | Use −2 dBFS for Bluetooth, which leaves codec headroom. |
| **Output gain** | −24…+12 dB | 0 | Overall makeup gain after the rider. | — |
| **Buffer** | 5…500 ms | 30 | Jitter buffer between source and output clocks. | Raise for Bluetooth or crackles. Lower (10–15) for wired, low-latency use. |

## How to read the screen

* The **Vocal** meter shows the dashed **target** line. In Static mode the vocal bar should hover around it once the rider settles.
* The dot next to **Vocal** lights up when a vocal is detected and the rider is allowed to move. When it is grey, the fader holds.
* The **Gain rider** fader shows the live gain. The red ticks are your max boost and max cut stops. If the fader often sits on a stop, raise that limit or adjust the target.
* **Limiter** shows the current gain reduction. Occasional 1–3 dB is fine. Constant reduction means lower the target or output gain.

## Recipes

**Karaoke / sing-along (music).** Relative mode, offset +4…+6 dB, boost 9, cut 6, speed 8, window 350 ms, strictness 0.6. If cymbals or synths pump with the vocal, raise strictness. If the vocal sounds thin, lower it.

**Podcast / speech.** Static −18 LUFS, boost 12, cut 12, speed 10, window 300 ms, look-ahead 15–25 ms, gate −55. If you have a noisy guest, raise the gate to −45 so their noise floor is never boosted.

**Movies / streams / YouTube.** Static −20 LUFS, boost 8, cut 10, speed 5, window 600 ms, tolerance 1 dB. This tames loud-music and quiet-dialogue swings without audible pumping.

**Night mode.** Static −24 LUFS, boost 12, cut 18, speed 8, limiter −3 dBFS.

## Signs something needs adjusting

| You hear… | Likely cause → fix |
|---|---|
| Pumping or breathing music between phrases | Speed too high or window too short. Lower the speed (≤ 6) and lengthen the window (≥ 500 ms). |
| Background noise swelling up in pauses | Gate too low. Raise the noise floor; also lower max boost. |
| First word of each sentence quiet | Raise look-ahead (20–30 ms) and/or speed. |
| Vocal never gets loud enough | The fader is sitting at max boost. Raise max boost or lower the target. |
| Fader jitters constantly | Raise tolerance (1–1.5 dB) and lengthen the window. |
| Relative mode moves on instrumental parts | Centred instruments are being read as vocal. Raise strictness; raise the gate. |

## Offline tuning

`vgr_offline` (built with the engine, and copied next to `VocalRider.exe`) runs the exact same DSP over a WAV file and can write a gain trace:

```
vgr_offline in.wav out.wav --mode relative --offset 4 --speed 8 --trace gain.csv
```

`gain.csv` holds time, gain, vocal, backing and output loudness, and vocal activity, so you can plot it and see exactly how the rider moved.
