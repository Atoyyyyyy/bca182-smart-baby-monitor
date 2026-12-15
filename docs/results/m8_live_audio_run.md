# Live hardware audio test (onboard microphone, end to end)

_Run 2026-12-15 19:04 with `backend/tools/live_audio_test.py` (seed 15)._

**Setup:** held-out test clips (never used in training) were played through the laptop speaker 10-15 cm from the RT-Spark (100 % volume). Capture path: ES8388 onboard mic (8 kHz, +24 dB PGA), then I2S3 DMA, AudioTask, 1 s windows over RW007 Wi-Fi as MQTT `babymon/spark01/audio`, then backend reassembly, features, HistGradientBoosting, and the 2-of-3 AlertEngine. A CRY alert was acknowledged through the API after each clip, the way a parent would, which reset the cooldown. The room had normal background noise (fan, street).

## Summary

| Metric | Value |
|---|---:|
| Cry clips that raised a CRY alert (recall) | **20/20** (100%) |
| Non-cry clips that raised a false alert | **6/20** |
| Precision / F1 (episode) | 0.77 / 0.87 |
| Latency, sound onset to alert stored and pushed (median / max) | 3.3 s / 8.3 s |

Latency includes the 2 s that the 2-of-3 rule needs: it can only confirm after the second positive 1 s window.

## Per clip

| # | Truth | Category | Source | Length s | Windows | Positive windows | max p | Alert | Latency s |
|---:|---|---|---|---:|---:|---:|---:|---|---:|
| 1 | non-cry | music:nutcracker | music | 5.7 | 7 | 0 | 0.257 | - |  |
| 2 | cry | crying_baby | esc50 | 5.4 | 9 | 4 | 0.905 | **CRY** | 3.299 |
| 3 | non-cry | music:sweetwaltz | music | 5.4 | 8 | 2 | 0.774 | - |  |
| 4 | non-cry | sneezing | esc50 | 5.4 | 8 | 3 | 0.963 | **CRY** | 3.798 |
| 5 | cry | cry_hungry | donateacry | 7.4 | 9 | 6 | 0.988 | **CRY** | 3.448 |
| 6 | cry | crying_baby | esc50 | 5.4 | 8 | 4 | 0.789 | **CRY** | 3.39 |
| 7 | cry | cry_hungry | donateacry | 7.3 | 9 | 7 | 0.994 | **CRY** | 2.994 |
| 8 | non-cry | crow | esc50 | 5.4 | 7 | 1 | 0.828 | - |  |
| 9 | cry | cry_hungry | donateacry | 7.5 | 10 | 7 | 0.991 | **CRY** | 2.589 |
| 10 | non-cry | music:drese2 | music | 5.5 | 9 | 6 | 0.995 | **CRY** | 2.402 |
| 11 | non-cry | music:pistachio | music | 5.5 | 9 | 3 | 0.988 | **CRY** | 6.103 |
| 12 | non-cry | music:fishin | music | 5.4 | 8 | 1 | 0.975 | - |  |
| 13 | cry | cry_hungry | donateacry | 7.5 | 7 | 4 | 0.996 | **CRY** | 5.545 |
| 14 | non-cry | adult_speech | fsdd | 3.3 | 3 | 1 | 0.804 | - |  |
| 15 | non-cry | music:drese | music | 5.5 | 8 | 5 | 0.99 | **CRY** | 1.123 |
| 16 | non-cry | vacuum_cleaner | esc50 | 5.5 | 8 | 3 | 0.623 | - |  |
| 17 | cry | crying_baby | esc50 | 5.5 | 6 | 4 | 0.987 | **CRY** | 1.372 |
| 18 | cry | cry_discomfort | donateacry | 7.4 | 9 | 3 | 0.858 | **CRY** | 8.293 |
| 19 | cry | cry_hungry | donateacry | 7.4 | 11 | 7 | 0.983 | **CRY** | 1.961 |
| 20 | cry | crying_baby | esc50 | 5.4 | 8 | 4 | 0.984 | **CRY** | 3.748 |
| 21 | non-cry | laughing | esc50 | 5.5 | 5 | 0 | 0.465 | - |  |
| 22 | non-cry | clapping | esc50 | 5.5 | 5 | 2 | 0.736 | - |  |
| 23 | cry | crying_baby | esc50 | 5.5 | 9 | 5 | 0.981 | **CRY** | 2.795 |
| 24 | cry | crying_baby | esc50 | 5.5 | 7 | 5 | 0.991 | **CRY** | 2.769 |
| 25 | cry | cry_hungry | donateacry | 7.3 | 11 | 8 | 0.965 | **CRY** | 5.23 |
| 26 | non-cry | footsteps | esc50 | 5.5 | 9 | 5 | 0.988 | **CRY** | 1.297 |
| 27 | non-cry | rain | esc50 | 5.5 | 8 | 0 | 0.277 | - |  |
| 28 | non-cry | rooster | esc50 | 5.5 | 5 | 1 | 0.835 | - |  |
| 29 | cry | cry_hungry | donateacry | 7.5 | 11 | 6 | 0.955 | **CRY** | 3.228 |
| 30 | non-cry | dog | esc50 | 5.5 | 9 | 5 | 0.993 | **CRY** | 2.92 |
| 31 | non-cry | cat | esc50 | 5.5 | 7 | 1 | 0.778 | - |  |
| 32 | cry | cry_hungry | donateacry | 7.4 | 10 | 6 | 0.998 | **CRY** | 4.28 |
| 33 | non-cry | door_wood_knock | esc50 | 5.4 | 3 | 0 | 0.544 | - |  |
| 34 | non-cry | keyboard_typing | esc50 | 5.5 | 0 | 0 | None | - |  |
| 35 | cry | crying_baby | esc50 | 5.5 | 8 | 5 | 0.987 | **CRY** | 3.433 |
| 36 | cry | cry_hungry | donateacry | 7.4 | 7 | 4 | 0.995 | **CRY** | 5.309 |
| 37 | cry | cry_hungry | donateacry | 7.4 | 11 | 6 | 0.99 | **CRY** | 2.952 |
| 38 | non-cry | coughing | esc50 | 5.5 | 8 | 0 | 0.365 | - |  |
| 39 | cry | cry_hungry | donateacry | 7.2 | 9 | 7 | 0.996 | **CRY** | 3.588 |
| 40 | cry | crying_baby | esc50 | 5.5 | 9 | 6 | 0.992 | **CRY** | 1.467 |

## Notes

- Speaker-to-microphone playback adds room reverberation, laptop-speaker colouring and background noise, so this is harder than the offline test set.
- Audio is processed in memory and discarded after inference. Only the probabilities above are stored.

