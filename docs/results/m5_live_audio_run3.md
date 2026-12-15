# Live hardware audio test (onboard microphone, end to end)

_Run 2026-12-15 16:22 with `backend/tools/live_audio_test.py` (seed 7)._

**Setup:** held-out test clips (never used in training) were played through the laptop speaker about 20-30 cm from the RT-Spark. Capture path: ES8388 onboard mic (8 kHz, +24 dB PGA), then I2S3 DMA, AudioTask, 1 s windows over RW007 Wi-Fi as MQTT `babymon/spark01/audio`, then backend reassembly, features, HistGradientBoosting, and the 2-of-3 AlertEngine. A CRY alert was acknowledged through the API after each clip, the way a parent would, which reset the cooldown. The room had normal background noise (fan, street).

## Summary

| Metric | Value |
|---|---:|
| Cry clips that raised a CRY alert (recall) | **10/10** (100%) |
| Non-cry clips that raised a false alert | **3/10** |
| Precision / F1 (episode) | 0.77 / 0.87 |
| Latency, sound onset to alert stored and pushed (median / max) | 2.7 s / 3.3 s |

Latency includes the 2 s that the 2-of-3 rule needs: it can only confirm after the second positive 1 s window.

## Per clip

| # | Truth | Category | Source | Length s | Windows | Positive windows | max p | Alert | Latency s |
|---:|---|---|---|---:|---:|---:|---:|---|---:|
| 1 | cry | crying_baby | esc50 | 5.6 | 9 | 6 | 0.954 | **CRY** | 1.872 |
| 2 | cry | cry_burping | donateacry | 7.5 | 11 | 10 | 0.974 | **CRY** | 1.427 |
| 3 | non-cry | cat | esc50 | 5.5 | 10 | 7 | 0.866 | **CRY** | 2.246 |
| 4 | non-cry | adult_speech | fsdd | 3.0 | 7 | 1 | 0.768 | - |  |
| 5 | non-cry | door_wood_knock | esc50 | 5.5 | 9 | 1 | 0.759 | - |  |
| 6 | non-cry | laughing | esc50 | 5.4 | 9 | 1 | 0.699 | - |  |
| 7 | non-cry | clapping | esc50 | 5.4 | 9 | 2 | 0.718 | - |  |
| 8 | cry | cry_hungry | donateacry | 7.4 | 12 | 8 | 0.979 | **CRY** | 3.26 |
| 9 | cry | crying_baby | esc50 | 5.4 | 9 | 6 | 0.986 | **CRY** | 2.054 |
| 10 | non-cry | dog | esc50 | 5.5 | 9 | 3 | 0.85 | - |  |
| 11 | non-cry | keyboard_typing | esc50 | 5.5 | 9 | 0 | 0.328 | - |  |
| 12 | cry | cry_hungry | donateacry | 7.5 | 12 | 9 | 0.991 | **CRY** | 3.242 |
| 13 | cry | crying_baby | esc50 | 5.4 | 9 | 6 | 0.981 | **CRY** | 2.902 |
| 14 | non-cry | rooster | esc50 | 5.5 | 9 | 1 | 0.744 | **CRY** | 7.685 |
| 15 | cry | crying_baby | esc50 | 5.5 | 10 | 4 | 0.977 | **CRY** | 3.241 |
| 16 | non-cry | footsteps | esc50 | 5.5 | 9 | 0 | 0.557 | - |  |
| 17 | cry | crying_baby | esc50 | 5.5 | 9 | 6 | 0.957 | **CRY** | 2.586 |
| 18 | cry | cry_hungry | donateacry | 7.4 | 12 | 9 | 0.954 | **CRY** | 1.173 |
| 19 | non-cry | coughing | esc50 | 5.4 | 9 | 5 | 0.989 | **CRY** | 7.079 |
| 20 | cry | cry_hungry | donateacry | 7.5 | 11 | 4 | 0.947 | **CRY** | 2.738 |

## Notes

- Speaker-to-microphone playback adds room reverberation, laptop-speaker colouring and background noise, so this is harder than the offline test set.
- Audio is processed in memory and discarded after inference. Only the probabilities above are stored.

