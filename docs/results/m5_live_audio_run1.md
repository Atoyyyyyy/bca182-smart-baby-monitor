# Live hardware audio test (onboard microphone, end to end)

_Run 2026-12-15 15:37 with `backend/tools/live_audio_test.py` (seed 7)._

**Setup:** held-out test clips (never used in training) were played through the laptop speaker about 20-30 cm from the RT-Spark. Capture path: ES8388 onboard mic (8 kHz, +24 dB PGA), then I2S3 DMA, AudioTask, 1 s windows over RW007 Wi-Fi as MQTT `babymon/spark01/audio`, then backend reassembly, features, HistGradientBoosting, and the 2-of-3 AlertEngine. A CRY alert was acknowledged through the API after each clip, the way a parent would, which reset the cooldown. The room had normal background noise (fan, street).

## Summary

| Metric | Value |
|---|---:|
| Cry clips that raised a CRY alert (recall) | **2/10** (20%) |
| Non-cry clips that raised a false alert | **0/10** |
| Precision / F1 (episode) | 1.00 / 0.33 |
| Latency, sound onset to alert stored and pushed (median / max) | 3.3 s / 3.6 s |

Latency includes the 2 s that the 2-of-3 rule needs: it can only confirm after the second positive 1 s window.

## Per clip

| # | Truth | Category | Source | Length s | Windows | Positive windows | max p | Alert | Latency s |
|---:|---|---|---|---:|---:|---:|---:|---|---:|
| 1 | cry | crying_baby | esc50 | 6.0 | 0 | 0 | None | - |  |
| 2 | cry | cry_burping | donateacry | 7.4 | 6 | 2 | 0.931 | - |  |
| 3 | non-cry | cat | esc50 | 5.4 | 0 | 0 | None | - |  |
| 4 | non-cry | adult_speech | fsdd | 3.1 | 0 | 0 | None | - |  |
| 5 | non-cry | door_wood_knock | esc50 | 5.4 | 0 | 0 | None | - |  |
| 6 | non-cry | laughing | esc50 | 5.5 | 0 | 0 | None | - |  |
| 7 | non-cry | clapping | esc50 | 5.4 | 0 | 0 | None | - |  |
| 8 | cry | cry_hungry | donateacry | 7.4 | 3 | 1 | 0.961 | - |  |
| 9 | cry | crying_baby | esc50 | 5.4 | 0 | 0 | None | - |  |
| 10 | non-cry | dog | esc50 | 5.4 | 6 | 0 | 0.19 | - |  |
| 11 | non-cry | keyboard_typing | esc50 | 5.4 | 0 | 0 | None | - |  |
| 12 | cry | cry_hungry | donateacry | 7.5 | 9 | 6 | 0.904 | **CRY** | 3.559 |
| 13 | cry | crying_baby | esc50 | 5.5 | 5 | 0 | 0.154 | - |  |
| 14 | non-cry | rooster | esc50 | 5.5 | 4 | 0 | 0.026 | - |  |
| 15 | cry | crying_baby | esc50 | 5.4 | 3 | 1 | 0.75 | - |  |
| 16 | non-cry | footsteps | esc50 | 5.5 | 0 | 0 | None | - |  |
| 17 | cry | crying_baby | esc50 | 5.4 | 0 | 0 | None | - |  |
| 18 | cry | cry_hungry | donateacry | 7.5 | 11 | 2 | 0.764 | **CRY** | 2.968 |
| 19 | non-cry | coughing | esc50 | 5.4 | 3 | 0 | 0.175 | - |  |
| 20 | cry | cry_hungry | donateacry | 7.5 | 4 | 0 | 0.157 | - |  |

## Notes

- Speaker-to-microphone playback adds room reverberation, laptop-speaker colouring and background noise, so this is harder than the offline test set.
- Audio is processed in memory and discarded after inference. Only the probabilities above are stored.

