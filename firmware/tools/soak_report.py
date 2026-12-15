"""Summarise a serial soak log (HealthTask lines) into the RTOS metrics tables of docs/results/rtos_metrics.md.

    python firmware/tools/soak_report.py docs/results/m7/soak_10min_serial.txt  > table.md

Reads the 10 s health reports printed by HealthTask (src/main.c): free heap and its low-water mark, SensorTask period
and jitter, event-queue counters, audio-path counters, per-task stack high-water marks (words never used) and the
watchdog's worst check-in gap per task.
"""
import re
import sys

# name: (priority, stack words, trigger) -- from include/app_config.h, net_task.c, rw007.c and FreeRTOSConfig.h
TASKS = {
    "Tmr Svc":   (6, 256, "FreeRTOS software timers"),
    "audio":     (5, 384, "DMA half/full IRQ -> task notify, every 32 ms (256 frames at 8 kHz)"),
    "wifi_xfer": (4, 512, "RW007 SPI transfers: EXTI data-ready IRQ or TX queue"),
    "eventmgr":  (3, 1024, "app queue (sensor samples, cry/ack commands, keys), 100 ms timeout"),
    "net":       (3, 1024, "lwIP (NO_SYS) + MQTT poll loop, 5 ms wait on RX queue"),
    "sensor":    (2, 512, "periodic 100 ms (vTaskDelayUntil)"),
    "ui":        (2, 640, "periodic 50 ms (LCD, LEDs, buzzer, keys)"),
    "audio_tx":  (2, 384, "queue: one 1 s window to publish (16 x 1 KB MQTT)"),
    "health":    (1, 512, "periodic 1 s (watchdog service), report every 10 s"),
    "IDLE":      (0, 128, "idle"),
}
WD = {"sensor": "sensor", "eventmgr": "eventmgr", "ui": "ui", "net": "net", "audio": "audio"}

t_re = re.compile(r"^\[\s*([\d.]+)\]")
txt = open(sys.argv[1], encoding="utf-8", errors="replace").read().splitlines()
hwm, gap, ups = {}, {}, []
heap_free, heap_min, jit, per, err, ev, aud = [], [], [], [], [], [], []
for ln in txt:
    if "health up=" in ln:
        m = re.search(r"up=(\d+)s heap=(\d+) min=(\d+).*pub=(\d+) fail=(\d+).*period=(\d+)us jitter_max=(\d+)us err=(\d+)"
                      r".*queued=(\d+) sent=(\d+) pending=(\d+) dropped=(\d+) qdrop=(\d+)", ln)
        if m:
            v = [int(x) for x in m.groups()]
            ups.append(v[0]); heap_free.append(v[1]); heap_min.append(v[2]); per.append(v[5]); jit.append(v[6])
            err.append(v[7]); ev.append(dict(pub=v[3], fail=v[4], queued=v[8], sent=v[9], pending=v[10], dropped=v[11], qdrop=v[12]))
    elif "health audio" in ln:
        m = re.search(r"windows=(\d+) sent=(\d+) quiet=(\d+) dropped=(\d+) overruns=(\d+) level=(-?\d+)dBFS peak=(\d+) "
                      r"isr->task max=(\d+)us tx=(\d+)ms clipped=(\d+)", ln)
        if m:
            aud.append([int(x) for x in m.groups()])
    elif "stack HWM" in ln:
        for name, v in re.findall(r"([A-Za-z_ ]+?)=(\d+)", ln.split(":", 1)[1]):
            name = name.strip()
            hwm[name] = min(hwm.get(name, 1 << 30), int(v))
    elif "worst check-in gap" in ln:
        for name, v in re.findall(r"(\w+)=(\d+)", ln.split(":", 1)[1]):
            gap[name] = max(gap.get(name, 0), int(v))

if not ups:
    sys.exit("no health lines found")
dur = ups[-1] - ups[0]
print(f"Soak window: uptime {ups[0]} s to {ups[-1]} s (**{dur / 60:.1f} min**, {len(ups)} health reports).\n")
print("| Task | Prio | Trigger / period | Stack (words) | Min free (words) | Peak use | Worst check-in gap |")
print("|---|---:|---|---:|---:|---:|---:|")
for name, (prio, size, trig) in TASKS.items():
    free = hwm.get(name)
    use = f"{100 * (size - free) / size:.0f} %" if free is not None else "-"
    g = f"{gap[WD[name]]} ms" if name in WD and WD[name] in gap else "-"
    print(f"| {name} | {prio} | {trig} | {size} | {free if free is not None else '-'} | {use} | {g} |")
a0, a1 = aud[0], aud[-1]
e0, e1 = ev[0], ev[-1]
print("\n| Metric (over the soak window) | Value |\n|---|---:|")
print(f"| FreeRTOS heap (heap_4, 56 KB in CCM): free now / lowest ever | {heap_free[-1]} B / {min(heap_min)} B |")
print(f"| SensorTask period (last) / worst jitter since boot | {per[-1]} us / {max(jit)} us |")
print(f"| Sensor read errors | {err[-1] - err[0]} |")
print(f"| Audio windows captured / sent / quiet (gated) / dropped | {a1[0] - a0[0]} / {a1[1] - a0[1]} / {a1[2] - a0[2]} / {a1[3] - a0[3]} |")
print(f"| Audio DMA overruns (both halves pending) | {a1[4] - a0[4]} |")
print(f"| DMA ISR -> AudioTask latency, max since warm-up | {max(a[7] for a in aud)} us |")
print(f"| Window upload time (16 publishes), worst report | {max(a[8] for a in aud)} ms |")
print(f"| Clipped samples (after +12 dB digital gain) | {a1[9] - a0[9]} |")
print(f"| MQTT publishes / failed | {e1['pub'] - e0['pub']} / {e1['fail'] - e0['fail']} |")
print(f"| Events queued / sent / dropped (offline ring) | {e1['queued'] - e0['queued']} / {e1['sent'] - e0['sent']} / {e1['dropped'] - e0['dropped']} |")
print(f"| Watchdog resets during the soak | {sum(1 for ln in txt if 'reset cause' in ln or 'missed its check-in' in ln)} |")
