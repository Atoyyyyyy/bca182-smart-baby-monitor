#!/usr/bin/env bash
# Downloads the public datasets used for training/evaluation into ml/data/ (gitignored).
#   ESC-50   (K. Piczak, CC BY-NC 3.0)  - all 2000 clips (40 crying_baby + 49 other classes x 40)
#   donateacry corpus (cleaned set)     - real infant cries from many phones/uploaders
#   FSDD     (CC BY-SA 4.0)             - spoken digits (adult speech negatives, 6 speakers)
# Usage: bash ml/fetch_data.sh        (idempotent; re-run skips files already present)
set -euo pipefail
cd "$(dirname "$0")"
D=data
mkdir -p "$D/esc50/audio" "$D/donateacry" "$D/fsdd"

# --- ESC-50: metadata + selected clips (5 s, 44.1 kHz, 16-bit)
[ -s "$D/esc50/esc50.csv" ] || curl -sfL -o "$D/esc50/esc50.csv" \
  https://raw.githubusercontent.com/karolpiczak/ESC-50/master/meta/esc50.csv
python -I - "$D/esc50/esc50.csv" <<'EOF' | tr -d '\015' > "$D/esc50/selected.txt"
import csv, sys, collections
rows = list(csv.DictReader(open(sys.argv[1])))
take = collections.defaultdict(list)
for r in rows:
    take[r["category"]].append(r)
for cat, rs in sorted(take.items()):
    sel = rs   # v2: all 40 clips of every class (v1 used 6+2 per non-cry class; see docs/results/ml_eval.md)
    for r in sel:
        print(r["filename"])
EOF
echo "ESC-50: $(wc -l < "$D/esc50/selected.txt") clips selected"
( cd "$D/esc50/audio" && while read -r f; do [ -s "$f" ] || echo "$f"; done < ../selected.txt \
  | xargs -r -P 8 -I{} curl -sfL --retry 3 -o {} "https://github.com/karolpiczak/ESC-50/raw/master/audio/{}" )
echo "ESC-50: $(ls "$D/esc50/audio" | wc -l) files on disk"

# --- donateacry (cleaned) via sparse checkout
if [ ! -d "$D/donateacry/repo" ]; then
  git clone -q --depth 1 --filter=blob:none --sparse https://github.com/gveres/donateacry-corpus "$D/donateacry/repo"
  git -C "$D/donateacry/repo" sparse-checkout set donateacry_corpus_cleaned_and_updated_data
fi
echo "donateacry: $(find "$D/donateacry/repo/donateacry_corpus_cleaned_and_updated_data" -name '*.wav' | wc -l) wav files"

# --- FSDD recordings via sparse checkout
if [ ! -d "$D/fsdd/repo" ]; then
  git clone -q --depth 1 --filter=blob:none --sparse https://github.com/Jakobovski/free-spoken-digit-dataset "$D/fsdd/repo"
  git -C "$D/fsdd/repo" sparse-checkout set recordings
fi
echo "FSDD: $(ls "$D/fsdd/repo/recordings" | wc -l) wav files"

# --- Music (test-only negatives): 11 openly licensed recordings from the librosa example data (licence per .txt)
mkdir -p "$D/music/raw"
for kv in "vibeace|Kevin_MacLeod_-_Vibe_Ace.hq" "choice|admiralbob77_-_Choice_-_Drum-bass.hq"   "nutcracker|Kevin_MacLeod_-_P_I_Tchaikovsky_Dance_of_the_Sugar_Plum_Fairy.hq"   "brahms|Hungarian_Dance_number_5_-_Allegro_in_F_sharp_minor_%28string_orchestra%29.hq"   "trumpet|sorohanro_-_solo-trumpet-06.hq" "fishin|Karissa_Hobbs_-_Lets_Go_Fishin.hq"   "sweetwaltz|147793__setuniman__sweet-waltz-0i-22mi.hq"   "pistachio|442789__lena-orsa__happy-music-pistachio-ice-cream-ragtime.hq" "drese|drese-midi.hq"   "drese2|drese-tempo.hq" "snare|snare-accelerate"; do
  k=${kv%%|*}; stem=${kv#*|}; base=https://raw.githubusercontent.com/librosa/data/main/audio
  [ -s "$D/music/raw/$k.ogg" ] || curl -sfL --retry 3 -o "$D/music/raw/$k.ogg" "$base/$stem.ogg"
  [ -s "$D/music/raw/$k.txt" ] || curl -sfL --retry 3 -o "$D/music/raw/$k.txt" "$base/${stem%.hq}.txt"
done
echo "music: $(ls "$D/music/raw/"*.ogg | wc -l) tracks (excerpts: python ml/music_testset.py in the trainer)"
echo "fetch done"
