"""Join opt-in acceptance frame IDs to existing CPU/GPU diagnostics; no FPS inference."""
import json
import math
import re
import sys
from collections import defaultdict
from pathlib import Path


def summary(values):
    values = sorted(values)
    if not values:
        return {"samples": 0, "unmeasured": True}
    return {"samples": len(values), "p50_ms": values[math.ceil(len(values) * .5)-1],
            "p95_ms": values[math.ceil(len(values) * .95)-1], "max_ms": values[-1]}


def analyze(path):
    records, frames, gpu, passes = [], {}, defaultdict(list), defaultdict(lambda: defaultdict(list))
    contexts = {}
    schema, errors, environment_errors = [], [], []
    startup = []
    for line in Path(path).read_text(encoding="utf-8", errors="replace").splitlines():
        if "RESOURCE_ACCEPTANCE_JSON " in line:
            records.append(json.loads(line.split("RESOURCE_ACCEPTANCE_JSON ", 1)[1]))
        if "FRAME_SAMPLE_SCHEMA " in line:
            schema = line.split("FRAME_SAMPLE_SCHEMA ", 1)[1].split(",")
        match = re.search(r"FRAME_SAMPLE Id=(\d+) Context=(\d+) Flags=(\d+) Values=(.*)", line)
        if match:
            frames[int(match[1])] = list(map(float, match[4].split(",")))
            contexts[int(match[1])] = int(match[2]) & 3
        match = re.search(r"GPU_FRAME_SAMPLE Id=(\d+).* ExecuteMs=([\d.eE+-]+)", line)
        if match:
            gpu[int(match[1])].append(float(match[2]))
        match = re.search(r"GPU_PASS_SAMPLE Id=(\d+).* Name=(\w+) ExecuteMs=([\d.eE+-]+)", line)
        if match:
            passes[match[2]][int(match[1])].append(float(match[3]))
        if "REGISTRY_" in line or "Editor startup ready:" in line:
            startup.append(line)
        if "[error]" in line or "VUID-" in line or "Run-Time Check Failure" in line:
            (environment_errors if "Steam" in line and ".json" in line else errors).append(line)
    result = {"log": str(path), "config": next((x for x in records if x["event"] == "config"), None),
              "result": next((x for x in records if x["event"] == "result"), None),
              "upload_boundaries": [x for x in records if x["event"] == "upload_boundary"],
              "preview_measurements": [x for x in records if x["event"] == "preview_measurement"],
              "preview_matrix_config": next((x for x in records if x["event"] == "preview_matrix_config"), None),
              "sample_resets": [x for x in records if x["event"] == "sample_reset"],
              "view_restores": [x for x in records if x["event"] == "view_state_restored"],
              "errors": errors, "loader_environment_errors": environment_errors, "startup": startup,
              "measurements": []}
    for measurement in (x for x in records if x["event"] == "measurement"):
        ids = measurement.pop("frame_ids")
        measurement["qualified_frames"] = len(ids)
        measurement["cpu_missing"] = len([i for i in ids if i not in frames])
        measurement["gpu_missing"] = len([i for i in ids if i not in gpu])
        measurement["view_contexts"] = sorted({contexts[i] for i in ids if i in contexts})
        measurement["cpu"] = {name: summary([frames[i][index] for i in ids if i in frames]) for index, name in enumerate(schema)}
        measurement["gpu_total"] = summary([sum(gpu[i]) for i in ids if i in gpu])
        # Inclusive Model contains its own Cull/Geometry children. Never add them.
        measurement["gpu_passes"] = {name: summary([sum(samples[i]) for i in ids if i in samples]) for name, samples in passes.items()}
        result["measurements"].append(measurement)
    result["passed"] = bool(result["result"] and result["result"]["pass"] and not errors and result["measurements"] and
                            all(not m["cpu_missing"] for m in result["measurements"]))
    if result["preview_matrix_config"]:
        layouts = [m["layout"] for m in result["measurements"]]
        result["fixed_layout"] = len(layouts) == 6 and all(x == layouts[0] for x in layouts)
        views = [m["view_contexts"] for m in result["measurements"]]
        result["fixed_layout"] = result["fixed_layout"] and len(views[0]) == 1 and all(x == views[0] for x in views)
        result["passed"] = result["passed"] and result["fixed_layout"] and len(result["preview_measurements"]) == 6 and all(
            not m["gpu_missing"] for m in result["measurements"])
    return result


if __name__ == "__main__":
    result = analyze(sys.argv[1])
    print(json.dumps(result, ensure_ascii=False, indent=2))
    sys.exit(0 if result["passed"] else 1)
