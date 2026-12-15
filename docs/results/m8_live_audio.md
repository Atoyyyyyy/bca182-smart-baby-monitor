# M8: Over-the-air test, 20 cry + 20 non-cry held-out clips (v4, board microphone)

Run 2026-12-15 18:57–19:04 with `backend/tools/live_audio_test.py --n-cry 20 --n-neg 20 --n-music 6 --seed 15
--room-seconds 30`. Per-clip table: [`m8_live_audio_run.md`](m8_live_audio_run.md) (JSON alongside).
Board serial log for the same period: `m8/serial_ota20_log.txt`. Phone delivery: [`e2e_latency.md`](e2e_latency.md).

**Setup.**

- **Clips:** every clip is from the held-out test split (`ml_dataset_split.csv`, `split=test`). None was used for
  training, feature design or threshold choice. Cries: 8 ESC-50 `crying_baby` (all of fold 5) and 12 donateacry
  clips from held-out uploaders. Negatives were chosen to be hard: 6 real music excerpts (one per track), speech,
  laughing, coughing, sneezing, animals and household sounds.
- **Playback:** the clips came from the laptop speaker at 100 % volume, 10–15 cm from the RT-Spark, with the
  room fan running.
- **Pipeline under test:** firmware 0.6.0 (adaptive gate) and backend model **v4** (threshold 0.610, 2-of-3 rule).
  The phone ran the app's foreground service.
- **Between clips:** each alert was acknowledged through the API, as a parent would, so every clip starts a
  fresh episode.

## Results

| Metric | Value |
|---|---:|
| Cry clips that raised a CRY alert (recall) | **20/20** |
| Non-cry clips that raised an alert | **6/20** (precision 0.77, F1 0.87) |
| 30 s of room noise only ("silence" with the fan) | 4 windows sent, **0 alerts** |
| Cry alerts delivered to the phone | **20/20** |
| Sound start → phone notification | median **2.75 s**, max 7.74 s |
| Backend alert → phone | median 0.02 s |

### Confusion matrix (episode level, 40 clips)

| | predicted non-cry | predicted cry |
|---|---:|---:|
| **actual non-cry** | 14 (TN) | 6 (FP) |
| **actual cry** | 0 (FN) | 20 (TP) |

### False alarms by type

| Negative type | Clips | Alerts | Which |
|---|---:|---:|---|
| Music | 6 | 3 | two chorales (`drese`, `drese2`), ragtime piano (`pistachio`) |
| Human non-cry (speech, laughing, coughing, sneezing) | 4 | 1 | sneezing |
| Animals (crow, rooster, dog, cat) | 4 | 1 | dog |
| Household (vacuum, footsteps, rain, door knock, keyboard, clapping) | 6 | 1 | footsteps |

**Offline and over-the-air agree on music.** The same three music clips alert in the offline evaluation of v4
(`ml_eval_music.md`), and the same three don't (folk song with vocals, waltz, celesta). The board microphone and
the room did not change the model's decisions on music. The remaining music errors are a model limitation, not a
capture problem.

## Comparison with the earlier live runs (M5)

| Run | Model | Clips | Cries alerted | False alarms | Median sound → alert |
|---|---|---|---:|---:|---:|
| M5 run 2 | v2 | 10 + 10 | 5/10 | 0/10 | 3.0 s |
| M5 run 3 | v3 | 10 + 10 | 10/10 | 3/10 | 2.7 s |
| **M8** | **v4** | **20 + 20** (incl. 6 music) | **20/20** | **6/20** | 2.7 s (to the phone) |

The design choice stays the same: for a baby monitor a missed cry costs more than a false alarm that the parent
dismisses with one tap. With 20 + 20 clips the 95 % intervals are still wide (recall 83–100 %, false-alarm rate
12–54 %). These numbers show the behaviour on this board in this room, not a population rate.
