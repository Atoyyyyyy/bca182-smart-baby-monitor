# ML evaluation: music negatives (test-only)

The brief asks for unseen non-cry clips covering speech, **music**, household noise and silence. ESC-50, FSDD and donateacry contain no music, so this set adds **11 openly licensed music recordings** (**31 clips** of 5 s, up to 3 non-overlapping excerpts per track). They were **never used for training, feature design or threshold selection**. The evaluation uses exactly the deployed pipeline: 8 kHz, 1 s windows, silence gate, the model's threshold and the 2-of-3 alert rule.

## Result

| Model | Threshold | Music clips that raised an alert | Windows at/above threshold |
|---|---:|---:|---:|
| v4 (deployed) | 0.61 | **8/31** | 62/274 |
| v3 | 0.539 | **14/31** | 89/274 |
| v2 | 0.567 | **13/31** | 87/274 |

## Per clip (v4 (deployed))

| Clip | Track | Style | Max p | Alert |
|---|---|---|---:|:---:|
| music_brahms_0.wav | brahms | string orchestra | 0.712 | no |
| music_brahms_1.wav | brahms | string orchestra | 0.656 | no |
| music_brahms_2.wav | brahms | string orchestra | 0.688 | no |
| music_choice_0.wav | choice | drum and bass | 0.172 | no |
| music_choice_1.wav | choice | drum and bass | 0.039 | no |
| music_choice_2.wav | choice | drum and bass | 0.039 | no |
| music_drese2_0.wav | drese2 | chorale, solo trumpet | 0.958 | **yes** |
| music_drese2_1.wav | drese2 | chorale, solo trumpet | 0.963 | **yes** |
| music_drese2_2.wav | drese2 | chorale, solo trumpet | 0.943 | no |
| music_drese_0.wav | drese | chorale, 5 instruments | 0.975 | no |
| music_drese_1.wav | drese | chorale, 5 instruments | 0.975 | **yes** |
| music_drese_2.wav | drese | chorale, 5 instruments | 0.991 | **yes** |
| music_fishin_0.wav | fishin | folk song with female vocals | 0.966 | **yes** |
| music_fishin_1.wav | fishin | folk song with female vocals | 0.915 | no |
| music_fishin_2.wav | fishin | folk song with female vocals | 0.28 | no |
| music_nutcracker_0.wav | nutcracker | classical, celesta (music-box like) | 0.156 | no |
| music_nutcracker_1.wav | nutcracker | classical, celesta (music-box like) | 0.006 | no |
| music_nutcracker_2.wav | nutcracker | classical, celesta (music-box like) | 0.586 | no |
| music_pistachio_0.wav | pistachio | ragtime piano | 0.339 | no |
| music_pistachio_1.wav | pistachio | ragtime piano | 0.572 | no |
| music_pistachio_2.wav | pistachio | ragtime piano | 0.902 | **yes** |
| music_snare_0.wav | snare | snare drum, accelerating | 0.067 | no |
| music_snare_1.wav | snare | snare drum, accelerating | 0.13 | no |
| music_snare_2.wav | snare | snare drum, accelerating | 0.022 | no |
| music_sweetwaltz_0.wav | sweetwaltz | waltz | 0.993 | **yes** |
| music_sweetwaltz_1.wav | sweetwaltz | waltz | 0.237 | no |
| music_sweetwaltz_2.wav | sweetwaltz | waltz | 0.874 | no |
| music_trumpet_0.wav | trumpet | solo jazz trumpet | 0.76 | **yes** |
| music_vibeace_0.wav | vibeace | jazz/lounge | 0.655 | no |
| music_vibeace_1.wav | vibeace | jazz/lounge | 0.151 | no |
| music_vibeace_2.wav | vibeace | jazz/lounge | 0.036 | no |

## Sources and licences

| Track | Licence / attribution (from the source's licence file) |
|---|---|
| brahms | Hungarian Dance number 5 by Johannes Brahms / US Army Strings is in the Public Domain. From Musopen: https://musopen.org/music/43805-hungarian-dance-no-5-in-f-sharp-minor-woo-1-string-orchestra-arr/ Public Domain https:/ |
| choice | Choice by Admiral Bob (c) copyright 2020 Licensed under a Creative Commons Attribution Noncommercial (3.0) license. http://dig.ccmixter.org/files/admiralbob77/61638 Ft: Snowflake https://creativecommons.org/licenses/by-n |
| drese | Jesu geh voran by Adam Drese Excerpted from: [1] Stefan Balke, Axel Berndt, and Meinard Müller. ChoraleBricks: A Modular Multitrack Dataset for Wind Music Research Transaction of the International Society for Music Infor |
| drese2 | Jesu geh voran by Adam Drese Re-recorded on trumpet by Stefan Balke CC-BY 4.0: https://creativecommons.org/licenses/by/4.0/ |
| fishin | Let's Go Fishin' by Karissa Hobbs is licensed under a Creative Commons Attribution License. From the Free Music Archive: https://freemusicarchive.org/music/Karissa_Hobbs/Age_of_Flowers/09_Lets_Go_Fishin CC-BY https://cre |
| nutcracker | P. I. Tchaikovsky: Dance of the Sugar Plum Fairy by Kevin MacLeod is licensed under a Creative Commons Attribution License. From the Free Music Archive: https://freemusicarchive.org/music/Kevin_MacLeod/Classical_Sampler/ |
| pistachio | Pistachio Ice Cream Ragtime by The Piano Lady (Lena Orsa) https://freesound.org/people/lena_orsa/sounds/442789/ CC-BY NC 3.0: https://creativecommons.org/licenses/by-nc/3.0/ |
| snare | Accelerating snare drum by Brian McFee Developed using the sample https://freesound.org/people/sakebeats/sounds/176345/ by sakebeats (CC0). CC-BY 4.0: https://creativecommons.org/licenses/by/4.0/ |
| sweetwaltz | sweet waltz 0I_22mi by Setuniman https://freesound.org/people/Setuniman/sounds/147793/ www.freesound.org/people/setuniman/ CC BY-NC 3.0: https://creativecommons.org/licenses/by-nc/3.0/ |
| trumpet | Part of "Jazz Trumpet Loops Pack in F 90 bpm" by Mihai Sorohan All parts in this pack are in F, mostly Blues and Dorian scale and all are in stereo acidized .wav format, 16 bit, 44.1 khz sample rate, 90 bpm. From Freesou |
| vibeace | Vibe Ace by Kevin MacLeod is licensed under a Creative Commons Attribution License. From the Free Music Archive: https://freemusicarchive.org/music/Kevin_MacLeod/Jazz_Sampler/Vibe_Ace CC-BY https://creativecommons.org/li |

Recordings are downloaded by `ml/fetch_data.sh` into the git-ignored `ml/data/music/` and are not redistributed in this repository.
