"""Analyze one standalone Player recorder snapshot; never sum GPU intervals."""
import json
import sys
from collections import defaultdict
from pathlib import Path
from analyze_profiler_acceptance import summary


def analyze(capture):
    if capture.get("schema") != "sentwin.cpu-capture" or capture.get("version") != 3:
        raise ValueError("Unexpected capture schema")
    frames = [f for f in capture["frames"] if f["valid"]]
    if not frames:
        raise ValueError("No valid Player CPU frames")
    end = frames[-1]["begin_ns"]
    frames = [f for f in frames if f["begin_ns"] >= end - 10_000_000_000]
    names = capture["stage_names"]
    def stage(frame, name):
        return frame["exclusive_ms"][names.index(name)]
    waits, work = [], []
    for frame in frames:
        observed = [stage(frame, n) for n in ("GpuWaitCPU", "FrameFenceWait", "ImageFenceWait", "Acquire")]
        wait = sum(v or 0 for v in observed) if any(v is not None for v in observed) else None
        waits.append(wait)
        work.append(None if wait is None else max(0, frame["host_span_ms"] - wait - (stage(frame, "Present") or 0) - (stage(frame, "IntentionalThrottle") or 0)))
    gpu = defaultdict(list)
    for frame in capture["gpu_frames"]:
        for row in frame["instances"]:
            if row["state"] == "Valid":
                gpu[str((row["pass"], row["view"], row["owner"], row["face"], frame["queue_family"], frame["queue_index"]))].append(row["milliseconds"])
    latest = {event["id"]: event for event in capture["task_events"]}
    tasks = defaultdict(lambda: defaultdict(list))
    for event in latest.values():
        for metric in ("queue_wait_ms", "execution_ms", "awaiting_commit_ms", "commit_ms"):
            if event.get(metric) is not None:
                tasks[event["type"]][metric].append(event[metric])
    return dict(schema="sentwin.player-profiler-summary", version=1, samples=len(frames),
        begin_ns=frames[0]["begin_ns"], end_ns=end,
        window_seconds=(end-frames[0]["begin_ns"])/1e9,
        window="last up-to-10s within bounded 1024 CPU/128 GPU frames, not full-process peaks",
        host_span_ms=summary([f["host_span_ms"] for f in frames]),
        host_interval_ms=summary([f["host_interval_ms"] for f in frames]),
        wait_cpu_ms=summary(waits), nonwaiting_host_wall_ms=summary(work),
        stages={name: summary([f["exclusive_ms"][i] for f in frames]) for i, name in enumerate(names)},
        counter_max={name: max(f["counters"][i] for f in frames) for i, name in enumerate(capture["counter_names"])},
        gpu_instances={key: summary(values) for key, values in gpu.items()},
        task_types={kind: {key: summary(values) for key, values in metrics.items()} for kind, metrics in tasks.items()},
        dropped=capture["dropped"], producer_overflow=capture["producer_overflow"], recorder_faults=capture["recorder_faults"])


if __name__ == "__main__":
    path = Path(sys.argv[1]).resolve()
    result = analyze(json.loads(path.read_text(encoding="utf-8")))
    destination = path.with_name("player-profiler-summary.json")
    with destination.open("x", encoding="utf-8") as stream:
        json.dump(result, stream, ensure_ascii=False, indent=2)
    print(json.dumps(dict(samples=result["samples"], window_seconds=result["window_seconds"], evidence=str(destination))))
