"""Offline analysis of the opt-in fixture. Missing samples stay missing; no FPS gate."""
import json
import math
import sys
from collections import defaultdict
from pathlib import Path


def summary(values):
    values = sorted(v for v in values if v is not None and math.isfinite(v) and v >= 0)
    return None if not values else dict(samples=len(values), p50_ms=values[math.ceil(len(values)*.5)-1],
                                       p95_ms=values[math.ceil(len(values)*.95)-1], max_ms=values[-1])


def audit_timeline(records, capture):
    markers = {r["event"]: r for r in records if r["event"].startswith("audit_")}
    start = markers["audit_start"]["time_ns"]
    groups = defaultdict(list)
    for item in capture["task_events"]:
        if item["queued_ns"] >= start:
            groups[item["id"]].append(item)
    tasks, edges = [], []
    tracked = {"ModelLoad", "TextureDecode", "PreviewCpu", "ModelImport"}
    ms = lambda ns: ns / 1e6
    for task_id, events in groups.items():
        events.sort(key=lambda e: (e["time_ns"], e["kind"]))
        tail = events[-1]
        if tail["type"] not in tracked:
            continue  # unrelated maintenance and multi-attempt executions are not counted here
        begin, end = tail["started_ns"], tail["execution_end_ns"]
        cancelled = next((e["time_ns"] for e in events if e["kind"] == 3), None)
        terminal = next((e["time_ns"] for e in reversed(events) if e["kind"] == 6), None)
        single_attempt = sum(e["kind"] == 1 for e in events) == 1
        if single_attempt and end > begin >= start:
            edges.extend(((begin, 1, task_id, tail["type"]), (end, -1, task_id, tail["type"])))
        tasks.append(dict(id=task_id, type=tail["type"], state=tail["state"], reason=tail["reason"],
                          queued_since_start_ms=ms(tail["queued_ns"]-start),
                          started_since_start_ms=ms(begin-start) if begin else None,
                          execution_end_since_start_ms=ms(end-start) if end else None,
                          queue_wait_ms=tail["queue_wait_ms"], execution_ms=tail["execution_ms"],
                          awaiting_commit_ms=tail["awaiting_commit_ms"], commit_ms=tail["commit_ms"],
                          cancel_to_terminal_ms=ms(terminal-cancelled) if cancelled and terminal and terminal >= cancelled else None))
    active, durations = {}, defaultdict(float)
    then, peak = start, 0
    for tick, delta, task_id, kind in sorted(edges):  # finishes first for equally timed endpoints
        if tick > then and active:
            durations[" + ".join(sorted(active.values()))] += ms(tick-then)
            peak = max(peak, len(active))
        if delta > 0:
            active[task_id] = kind
        else:
            active.pop(task_id)
        then = tick
    return dict(markers=markers, tasks=sorted(tasks, key=lambda t: t["id"]),
                peak_running_from_complete_intervals=peak, overlap_combinations_ms=dict(durations))


def analyze(root, audit_mode=None):
    logs = sorted((root / "logs").glob("SenTwinEditor-*.log"), key=lambda p: p.stat().st_mtime)
    if audit_mode is not None:
        pattern = f'"event":"audit_start","mode":"{audit_mode}"'
        logs = [log for log in logs if pattern in log.read_text(encoding="utf-8", errors="replace")]
    source_log = logs[-1]
    lines = source_log.read_text(encoding="utf-8", errors="replace").splitlines()
    records, malformed = [], []
    for index, line in enumerate(lines, 1):
        if "RESOURCE_ACCEPTANCE_JSON " not in line:
            continue
        try:
            records.append(json.loads(line.split("RESOURCE_ACCEPTANCE_JSON ", 1)[1]))
        except json.JSONDecodeError:
            malformed.append(index)  # aborted/truncated evidence is a failure, not silently ignored
    errors = [line for line in lines if ("[error]" in line or "VUID-" in line or "Run-Time Check Failure" in line)
              and not ("Steam" in line and ".json" in line)]
    result = dict(schema="sentwin.profiler-acceptance", version=1, root=str(root),
                  log=source_log.name,
                  configuration=next((r for r in records if r["event"] == "profiler_config"), None),
                  outcome=next((r for r in records if r["event"] == "result"), None), errors=errors, malformed_record_lines=malformed,
                  boundary=[r for r in records if r["event"] in ("upload_boundary", "cancel_to_scene_steady")],
                  measurements=[r for r in records if r["event"] == "profiler_measurement"],
                  maintenance=[{k: v for k, v in r.items() if k != "frame_ids"} for r in records if r["event"] == "measurement"],
                  captures=[])
    audit_marker = next((r for r in records if r["event"] == "audit_start"), None)
    capture_paths = [root / f'profiler-audit-{audit_marker["mode"]}.json'] if audit_marker else sorted(
        p for p in root.glob("profiler-*.json") if not p.name.startswith("profiler-summary"))
    for path in capture_paths:
        if not path.is_file() and audit_marker:
            continue  # failed/incomplete audit remains failed, keep its logs
        capture = json.loads(path.read_text(encoding="utf-8"))
        if capture.get("schema") != "sentwin.cpu-capture" or capture.get("version") != 3:
            raise ValueError("Unexpected capture schema")
        gpu = defaultdict(list)
        for frame in capture["gpu_frames"]:
            for row in frame["instances"]:
                if row["state"] == "Valid":
                    # Never sum inclusive passes, lights, faces, views or queues.
                    identity = (row["pass"], row["view"], row["owner"], row["face"], frame["queue_family"], frame["queue_index"])
                    gpu[str(identity)].append(row["milliseconds"])
        latest = {event["id"]: event for event in capture["task_events"]}
        cancellations = {event["id"]: event["time_ns"] for event in capture["task_events"] if event["kind"] == 3}
        task_types = defaultdict(lambda: defaultdict(list))
        for event in latest.values():
            for metric in ("queue_wait_ms", "execution_ms", "awaiting_commit_ms", "commit_ms"):
                if event.get(metric) is not None:
                    task_types[event["type"]][metric].append(event[metric])
            if event["id"] in cancellations and event["state"] == "Cancelled" and event["kind"] == 6:
                task_types[event["type"]]["cancel_to_terminal_ms"].append((event["time_ns"]-cancellations[event["id"]])/1e6)
        result["captures"].append(dict(file=path.name, cpu_frames=len(capture["frames"]),
            gpu_instances={key: summary(values) for key, values in gpu.items()},
            task_types={kind: {key: summary(values) for key, values in metrics.items()} for kind, metrics in task_types.items()},
            dropped=capture["dropped"], producer_overflow=capture["producer_overflow"],
            overwritten_task_events=capture.get("overwritten_task_events"),
            recorder_faults=capture["recorder_faults"]))
        if audit_marker:
            result["audit"] = audit_timeline(records, capture)
    result["passed"] = bool(result["configuration"] and result["outcome"] and result["outcome"]["pass"] and not errors and not malformed
                            and (not audit_marker or "audit" in result))
    return result


if __name__ == "__main__":
    root = Path(sys.argv[1]).resolve()
    result = analyze(root, sys.argv[3] if len(sys.argv) > 3 else None)
    name = sys.argv[2] if len(sys.argv) > 2 else "profiler-summary.json"
    if Path(name).name != name:
        raise ValueError("Summary must be a file name")
    destination = root / name
    if destination.exists():
        raise FileExistsError(destination)
    destination.write_text(json.dumps(result, ensure_ascii=False, indent=2), encoding="utf-8")
    print(json.dumps(dict(passed=result["passed"], measurements=len(result["measurements"]), evidence=str(destination))))
    sys.exit(0 if result["passed"] else 1)
