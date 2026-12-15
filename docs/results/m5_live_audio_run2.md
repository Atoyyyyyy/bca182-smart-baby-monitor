# Live hardware audio test (onboard microphone, end to end)

_Run 2026-12-15 15:46 with `backend/tools/live_audio_test.py` (seed 7)._

**Setup:** held-out test clips (never used in training) were played through the laptop speaker about 20-30 cm from the RT-Spark. Capture path: ES8388 onboard mic (8 kHz, +24 dB PGA), then I2S3 DMA, AudioTask, 1 s windows over RW007 Wi-Fi as MQTT `babymon/spark01/audio`, then backend reassembly, features, HistGradientBoosting, and the 2-of-3 AlertEngine. A CRY alert was acknowledged through the API after each clip, the way a parent would, which reset the cooldown. The room had normal background noise (fan, street).

## Summary

| Metric | Value |
|---|---:|
| Cry clips that raised a CRY alert (recall) | **5/10** (50%) |
| Non-cry clips that raised a false alert | **0/10** |
| Precision / F1 (episode) | 1.00 / 0.67 |
| Latency, sound onset to alert stored and pushed (median / max) | 3.0 s / 6.0 s |

Latency includes the 2 s that the 2-of-3 rule needs: it can only confirm after the second positive 1 s window.

## Per clip

| # | Truth | Category | Source | Length s | Windows | Positive windows | max p | Alert | Latency s |
|---:|---|---|---|---:|---:|---:|---:|---|---:|
| 1 | cry | crying_baby | esc50 | 5.6 | 9 | 2 | 0.921 | - |  |
| 2 | cry | cry_burping | donateacry | 7.5 | 12 | 6 | 0.965 | **CRY** | 2.11 |
| 3 | non-cry | cat | esc50 | 5.5 | 9 | 0 | 0.334 | - |  |
| 4 | non-cry | adult_speech | fsdd | 3.0 | 7 | 0 | 0.007 | - |  |
| 5 | non-cry | door_wood_knock | esc50 | 5.5 | 9 | 0 | 0.012 | - |  |
| 6 | non-cry | laughing | esc50 | 5.4 | 9 | 0 | 0.239 | - |  |
| 7 | non-cry | clapping | esc50 | 5.4 | 10 | 0 | 0.004 | - |  |
| 8 | cry | cry_hungry | donateacry | 7.5 | 11 | 4 | 0.87 | **CRY** | 5.995 |
| 9 | cry | crying_baby | esc50 | 5.5 | 9 | 0 | 0.286 | - |  |
| 10 | non-cry | dog | esc50 | 5.5 | 10 | 0 | 0.126 | - |  |
| 11 | non-cry | keyboard_typing | esc50 | 5.4 | 9 | 0 | 0.004 | - |  |
| 12 | cry | cry_hungry | donateacry | 7.5 | 11 | 7 | 0.934 | **CRY** | 2.847 |
| 13 | cry | crying_baby | esc50 | 5.5 | 9 | 1 | 0.789 | - |  |
| 14 | non-cry | rooster | esc50 | 5.5 | 10 | 0 | 0.289 | - |  |
| 15 | cry | crying_baby | esc50 | 5.4 | 9 | 4 | 0.955 | **CRY** | 2.979 |
| 16 | non-cry | footsteps | esc50 | 5.4 | 9 | 0 | 0.016 | - |  |
| 17 | cry | crying_baby | esc50 | 5.5 | 9 | 2 | 0.83 | - |  |
| 18 | cry | cry_hungry | donateacry | 7.4 | 11 | 2 | 0.614 | **CRY** | 3.27 |
| 19 | non-cry | coughing | esc50 | 5.5 | 9 | 0 | 0.392 | - |  |
| 20 | cry | cry_hungry | donateacry | 7.5 | 11 | 0 | 0.086 | - |  |

## Notes

- Speaker-to-microphone playback adds room reverberation, laptop-speaker colouring and background noise, so this is harder than the offline test set.
- Audio is processed in memory and discarded after inference. Only the probabilities above are stored.

