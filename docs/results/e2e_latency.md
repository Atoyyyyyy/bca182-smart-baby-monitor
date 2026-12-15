# End-to-end alert latency: sound -> board -> backend -> phone

Source: play log `play_ota20_v4.csv` + `/api/events`. Per-trial data: `e2e_latency.csv`. A trial is one held-out **cry** clip played through the laptop speaker 10-15 cm from the board. The phone (Android 10, same Wi-Fi) ran the app's foreground WebSocket service.

- Cry trials: **20**, alert raised: **20**, delivered to the phone: **20**
- Sound start -> backend alert: median **2.74 s**, min 0.77 s, max 7.69 s
- Backend alert -> phone notification: median **0.02 s**, min -0.03 s, max 0.15 s
- **Sound start -> phone notification**: median **2.75 s**, min 0.78 s, max 7.74 s
- Non-cry clips that raised an alert (false alarms): 6/20

Most of the latency is by design: the board sends 1 s windows and the 2-of-3 rule needs two cry windows, so about 2 s of crying must be heard before an alert can exist. Upload (~25 ms), inference (~7 ms) and the WebSocket push to the phone are small by comparison.

| Trial | Clip | Sound -> alert (s) | Alert -> phone (ms) | Sound -> phone (s) | Delivered |
|---:|---|---:|---:|---:|:---:|
| 2 | 5-198411-F-20.wav | 2.699 | 24 | 2.723 | Y |
| 5 | be21ef2a-a415-4e8b-bfe6-731bf9956e2c-1431320909516-1.7-f-26-hu.wav | 2.848 | 83 | 2.931 | Y |
| 6 | 5-151085-A-20.wav | 2.79 | -22 | 2.768 | Y |
| 7 | 3bb2445a-9ae9-4dc8-9a2e-86c696ffa405-1430122479873-1.7-m-26-hu.wav | 2.394 | -5 | 2.389 | Y |
| 9 | 4D43D6CD-C084-4081-ABF3-8B25951B2D75-1430146631-1.0-m-04-hu.wav | 1.989 | 0 | 1.989 | Y |
| 13 | 3BF71DAF-2A9E-4355-89D3-41AC37E94083-1437281306-1.1-f-26-hu.wav | 4.945 | 20 | 4.965 | Y |
| 17 | 5-198411-G-20.wav | 0.772 | 7 | 0.779 | Y |
| 18 | 999bf14b-e417-4b44-b746-9253f81efe38-1430845018393-1.7-m-26-ch.wav | 7.693 | 45 | 7.738 | Y |
| 19 | 7E4B9C14-F955-4BED-9B03-7F3096A6CBFF-1430232180-1.0-f-26-hu.wav | 1.361 | 34 | 1.395 | Y |
| 20 | 5-198411-A-20.wav | 3.148 | 54 | 3.202 | Y |
| 23 | 5-198411-E-20.wav | 2.195 | 23 | 2.218 | Y |
| 24 | 5-198411-D-20.wav | 2.169 | 32 | 2.201 | Y |
| 25 | c6fd9d60-0fa7-44c0-b3ce-0192527d7b81-1429978271017-1.7-m-04-hu.wav | 4.63 | -5 | 4.625 | Y |
| 29 | 743E7CCA-D32B-40B6-9541-9808122D3F6B-1436860161-1.1-f-26-hu.wav | 2.628 | -4 | 2.624 | Y |
| 32 | 743E7CCA-D32B-40B6-9541-9808122D3F6B-1436860028-1.1-f-26-hu.wav | 3.68 | 155 | 3.835 | Y |
| 35 | 5-198411-B-20.wav | 2.833 | -5 | 2.828 | Y |
| 36 | 08E9485B-2772-444B-A636-77E14DD14A8C-1431493441-1.0-m-04-hu.wav | 4.709 | 23 | 4.732 | Y |
| 37 | 7A864194-4B6B-4850-ABBF-0C2A8170107B-1436846824-1.1-f-26-hu.wav | 2.352 | -31 | 2.321 | Y |
| 39 | c6fd9d60-0fa7-44c0-b3ce-0192527d7b81-1430066825817-1.7-m-72-hu.wav | 2.988 | 106 | 3.094 | Y |
| 40 | 5-198411-C-20.wav | 0.867 | 8 | 0.875 | Y |
