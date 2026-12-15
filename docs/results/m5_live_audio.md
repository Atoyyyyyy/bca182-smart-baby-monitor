# M5: Live audio, from the onboard microphone to the alert

All tests use the RT-Spark's **onboard ES8388 microphone** (no external mic). The signal path is:

ES8388 (PGA +24 dB) → I2S3 full-duplex DMA at 8 kHz → AudioTask (+12 dB digital gain, energy gate) →
1 s window → 16 × 1 KB MQTT chunks over RW007 Wi-Fi → backend reassembly → 117 features → HistGradientBoosting →
2-of-3 AlertEngine → `CRY` event → WebSocket to the phone + `cmd` back to the board (buzzer, LCD).

Test protocol: `backend/tools/live_audio_test.py`. It plays **held-out test clips** through the laptop
speaker next to the board. These clips are listed with `split=test` in `ml_dataset_split.csv` and were never
used for training or for any tuning decision. The script reads the results back from the REST API, and
acknowledges each alert (as a parent would) so that every clip starts a fresh episode. All three runs used
the same 10 cry and 10 non-cry clips (seed 7). The non-cry clips are deliberately hard: cat, laughing, dog,
rooster, coughing, speech.

## Results

| Run | Setup | Model | Cries alerted (recall) | False alarms | Median latency |
|---|---|---|---:|---:|---:|
| 1 ([details](m5_live_audio_run1.md)) | speaker ~30 cm, 70 % volume, no digital gain, fan off | v2 | 2/10 | 0/10 | 3.3 s |
| 2 ([details](m5_live_audio_run2.md)) | speaker 10–15 cm, 100 % volume, **+12 dB gain**, room fan **on** | v2 | 5/10 | 0/10 | 3.0 s |
| 3 ([details](m5_live_audio_run3.md)) | same as run 2 | **v3** (in-room calibration) | **10/10** | 3/10 | **2.7 s** |

Latency is measured from the start of playback to the alert being stored and pushed. It includes the
~0.6 s PowerShell start-up before the sound begins, and the 2 s of audio that the 2-of-3 rule needs before it
can confirm. Phone delivery is measured separately (`e2e_latency.csv`, M8).

### What each iteration fixed

1. **Run 1 to run 2: signal level.** In run 1, 9 of 20 clips never crossed the board's −50 dBFS send gate.
   The laptop speaker at 30 cm only reached about −45 dBFS. Adding +12 dB of saturating digital gain
   (`AUDIO_DIGITAL_GAIN`) and moving the speaker closer fixed that: every clip was sent in run 2.
2. **Run 2 to run 3: domain gap.** Cries heard through the speaker, the room and the ES8388 scored much lower
   than in the offline test. Meanwhile the room's electric fan scored up to 0.9 on its own. The fan caused two
   false CRY alerts before run 1. The **v3** model adds in-room calibration data recorded through the board:
   48 **training-split** clips plus 60 s of fan noise (`ml/record_device.py`). The run 2 recordings of the
   held-out clips were kept as a separate device test set:

   | Same board recordings of held-out clips (offline replay) | v2 | v3 |
   |---|---:|---:|
   | cry clips alerted | 5/10 | **9/10** |
   | non-cry clips alerted | 0/10 | 0/10 |
   | window ROC-AUC | 0.868 | 0.889 |
   | fan/room windows above threshold | 0/36 | 4/36 |

   On the offline test set (section 4 of [ml_eval.md](ml_eval.md)), v3 stayed as good as v2 or better: episode F1
   0.907 → 0.917, false alarms on fresh negatives 15/294 → 11/294.

### The trade-off we accept

v3 catches every cry in the live run, but 3 of the 10 hard negatives (**cat, coughing, rooster**) also raised an
alert. Cat meows and coughs are the classic cry look-alikes. For a baby monitor, a missed cry costs more than a
false alarm that the parent can dismiss with one tap. The operating threshold (0.539) and the 2-of-3 rule are
in `AlertConfig`, and the app shows them in Settings. With only 10 + 10 live clips the intervals are wide.
These numbers show the trend, not precise rates.

## Device-side measurements (serial log `m5/serial_audio_cry_log.txt`, uptime ~38 min)

| Metric | Value |
|---|---:|
| Sample rate / window | 8 kHz, 1 s (8000 samples, 16 KB) |
| DMA half/full ISR → AudioTask latency (DWT), max since warm-up | **431 µs** |
| DMA overruns (both halves pending) | 0 |
| Windows captured / sent / dropped (transmitter busy) | 2242 / 2174 / 4 |
| Upload time per window (16 MQTT publishes) | 20–26 ms |
| Clipped samples after the +12 dB gain | 18 (of ~18 M) |
| Backend inference per window (features + model, idle machine) | 6.8 ms mean, 9.1 ms p95 |
| Stack headroom: audio / audio_tx tasks (words free) | 174 / 239 |

The serial log also shows the full loop on the board: `backend: CRY event_id=63 p=0.93`, buzzer and LCD
banner on, then `ACK event_id=63 (acknowledged in app)`, which silences it.

## Bring-up notes (for the report)

- **I2S3 pins:** found from the STM32F407 alternate-function table plus the BSP's CubeMX file. PC10–12
  belong to SDIO and PA4 to the DAC, so I2S3 is on PB3 (CK), PA15 (WS), PB5 (SD), PB4 (I2S3ext_SD, AF7)
  and PC7 (MCK). The ES8388 delivers the microphone on the **left** channel: the boot auto-select measured an
  RMS of 757 on the left and 3 on the right.
- **Full-duplex gotcha:** with a single write to `SPI3->DR`, the master sent one frame and then stopped
  clocking, and the RX DMA never advanced. Fix: a circular TX DMA (DMA1_Stream5) feeds zeros to the master forever.
- **Privacy:** the board only sends windows above the gate (plus 3 hold windows). The backend deletes audio
  right after inference and stores only the probability. The calibration recordings were made on purpose
  with `ml/record_device.py` during a session announced to the team, and they stay in the git-ignored `ml/data/`.
