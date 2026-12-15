"""Re-measure per-window inference latency of the deployed model (same method as train.py section 4.6).

  cd backend && MSYS_NO_PATHCONV=1 docker compose --profile ml run --rm trainer python /ml/bench_latency.py
Run it on an idle machine: the v3 training run measured while an Android Gradle build was using the CPU.
Updates ml_metrics.json["latency"] and the latency line in ml_eval.md.
"""
import json
import re
import time

import joblib
import numpy as np

from app import features as F
import train as T

b = joblib.load(T.OUT_MODEL)
model = b["model"]
test = [c for c in T.clip_list() if c["split"] == "test"][:60]
ws = [w for c in test for w in T.stream_windows(T.load_clip(c))][:200]
for w in ws[:10]:                                          # warm-up
    model.predict_proba(F.extract(w)[None, :])
lat = []
for w in ws:
    t0 = time.perf_counter()
    model.predict_proba(F.extract(w)[None, :])
    lat.append((time.perf_counter() - t0) * 1000)
res = dict(mean_ms=round(float(np.mean(lat)), 2), p95_ms=round(float(np.percentile(lat, 95)), 2), n=len(lat),
           note="re-measured on an idle machine with ml/bench_latency.py")
print(res)
m = json.load(open(f"{T.RES}/ml_metrics.json"))
m["latency"] = res
json.dump(m, open(f"{T.RES}/ml_metrics.json", "w"), indent=2)
md = open(f"{T.RES}/ml_eval.md", encoding="utf-8").read()
md = re.sub(r"mean \*\*[0-9.]+ ms\*\*, p95 \*\*[0-9.]+ ms\*\* \(n=\d+\)",
            f"mean **{res['mean_ms']} ms**, p95 **{res['p95_ms']} ms** (n={res['n']}; re-measured on an idle machine "
            "with `ml/bench_latency.py`, because the training run overlapped with an Android build)", md)
open(f"{T.RES}/ml_eval.md", "w", encoding="utf-8").write(md)
