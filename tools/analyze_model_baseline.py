"""Aggregate raw FrameDiagnostics samples, not percentiles of percentiles.

Bounded to 300000 CPU/GPU frames; rejects dropped samples. No third-party deps.
"""
import argparse
import json
import math
import re
from pathlib import Path

def percentile(values):
    values = sorted(values)
    if not values:
        return None
    return dict(samples=len(values), p50=values[math.ceil(len(values)*.5)-1],
                p95=values[math.ceil(len(values)*.95)-1], max=values[-1])

def trace_lines(path):
    with path.open(encoding='utf-8', errors='replace') as stream:
        yield from stream

def analyze(folder, warmup=30, seconds=60):
    if (folder/'invalid-run.json').exists(): raise ValueError('Run explicitly invalidated; see invalid-run.json')
    columns, frames, gpu, counters = [], {}, {}, []
    gpu_passes = {}
    dropped = 0
    events = []
    counter_blocks, block = [], None
    conditions_path = folder/'conditions.json'
    conditions = json.loads(conditions_path.read_text(encoding='utf-8-sig')) if conditions_path.exists() else {}
    expected_models = conditions.get('group', 'empty') != 'empty'
    for line in trace_lines(folder/'trace.log'):
        if 'FRAME_SAMPLE_SCHEMA ' in line:
            columns = line.split('FRAME_SAMPLE_SCHEMA ', 1)[1].strip().split(',')
        m = re.search(r'FRAME_SAMPLE Id=(\d+) Context=(\d+) Flags=(\d+) Values=(.*)', line)
        if m:
            ident, context, flags = map(int, m.group(1, 2, 3))
            values = list(map(float, m[4].strip().split(',')))
            if len(values) != len(columns):
                raise ValueError('Sample schema mismatch')
            frames[ident] = (context, flags, values)
            if block is not None and block['context'] == context:
                block['ids'].append(ident)
                block['flags'] |= flags
        m = re.search(r'GPU_FRAME_SAMPLE Id=(\d+).*ExecuteMs=([0-9.eE+-]+)', line)
        if m:
            # A refresh callback can submit twice inside one host frame.
            # Sum submissions for that host ID, rather than losing one result.
            gpu[int(m[1])] = gpu.get(int(m[1]), 0.0) + float(m[2])
        m = re.search(r'GPU_PASS_SAMPLE Id=(\d+).*Name=(\w+) ExecuteMs=([0-9.eE+-]+)', line)
        if m:
            entries = gpu_passes.setdefault(m[2], {})
            ident = int(m[1])
            entries[ident] = entries.get(ident, 0.0) + float(m[3])
            if len(entries) > 300000 or len(gpu_passes) > 64:
                raise ValueError('Bounded GPU pass capacity exceeded')
        m = re.search(r'FRAME_WINDOW .*Dropped=(\d+)', line)
        if m:
            dropped += int(m[1])
            if dropped: raise ValueError(f'Overwritten diagnostic samples: {dropped}')
            tags = dict(re.findall(r'(\w+)=([0-9.eE+-]+)', line))
            block = dict(context=int(tags['Context']), frames=int(tags['Frames']), ids=[], flags=0, counts={})
            counter_blocks.append(block)
        if block is not None and 'FRAME_COUNTER ' in line:
            block['counts'].update({k:int(v) for k,v in re.findall(r'(\w+)=(\d+)',line) if k!='Context'})
        if block is not None and 'FRAME_RECORD_COUNTER ' in line:
            match = re.search(r'Name=(\w+) Count=(\d+)',line)
            if match: block['counts'][match[1]]=int(match[2])
        if 'FRAME_RECORD_COUNTER ' in line or 'FRAME_COUNTER ' in line:
            counters.append(line.strip())
        if any(x in line for x in ('MODEL_LOAD_TIMING', 'Model FirstCompleteOutline:',
                                   'Model Import Baseline', 'PerformanceBaselineConfig', 'LargeModelPerformanceBaseline')):
            events.append(line.strip())
        if len(frames) > 300000 or len(gpu) > 300000 or len(counters) > 100000:
            raise ValueError('Bounded analysis capacity exceeded')
    if not columns or dropped:
        raise ValueError(f'Missing schema or overwritten samples: {dropped}')
    runs, current = [], []
    elapsed = 0
    duration = 0
    for ident, (context, flags, values) in sorted(frames.items()):
        if flags or (context & 3) != 1 or bool(context & 8) != expected_models:
            current, elapsed, duration = [], 0, 0
            continue
        elapsed += values[0]/1000
        if elapsed <= warmup:
            continue
        current.append((ident, values))
        duration += values[0]/1000
        if duration >= seconds:
            runs.append(current)
            current, elapsed, duration = [], warmup, 0  # contiguous 60s subwindows, not independent process restarts
            if len(runs) == 3:
                break
    results = []
    rejected_windows = []
    for run in runs:
        rows = [values for _, values in run]
        stages = {name: percentile([row[i] for row in rows]) for i, name in enumerate(columns)}
        groups = {
            'DemandTotal': ['DemandLod','DemandSources','DemandCandidates','DemandPriority','DemandHistorySort',
                'DemandResidency','DemandBudget','DemandRestore','PriorityFrustum','PriorityProjection','PriorityHistory',
                'ResidencyState','ResidencyRange','ResidencyPoolLock','ResidencyAllocatorLock','ResidencyPageLookup',
                'ResidencyAllocationCheck','ResidencyHistory','BudgetSort'],
            'ResidencyTotal': ['DemandResidency','ResidencyState','ResidencyRange','ResidencyPoolLock',
                'ResidencyAllocatorLock','ResidencyPageLookup','ResidencyAllocationCheck','ResidencyHistory'],
            'BudgetTotal': ['DemandBudget','BudgetSort'],
            'VisibilityTotal': ['Visibility','VisibilityKey','VisibilityCandidates'],
            'ReferencesTotal': ['References','InFlightReferences'],
            # Upper bound, not a pure driver API timer: indexed preparation and
            # statistics are included. Never add phase percentiles afterwards.
            'IndexedSubmitAndBind': ['IndexedCommandRecord','PipelineBufferBind'],
            'CommandRecordTotal': ['CommandRecordExclusive','Shadow','Visibility','VisibilityKey',
                'VisibilityCandidates','BatchPreparation','StaticBatchBuild','InstanceUpdate',
                'MaterialBinding','DescriptorLookup','DescriptorCreate','DrawGuardPreparation',
                'CullCommandRecord','DrawTraversal','IndexedCommandRecord','LegacyCommandRecord',
                'PipelineBufferBind','SceneModelRecordExclusive','GameModelRecordExclusive'],
        }
        for name, fields in groups.items():
            if not all(field in columns for field in fields):
                continue  # Older/synthetic schemas must not report a partial group as complete.
            indices = [columns.index(field) for field in fields]
            stages[name] = percentile([sum(row[i] for i in indices) for row in rows])
        ids = {ident for ident, _ in run}
        blocks = [b for b in counter_blocks if b['ids'] and not b['flags'] and
                  min(b['ids']) >= min(ids) and max(b['ids']) <= max(ids)]
        counter_frames = sum(b['frames'] for b in blocks)
        counts = {}
        for b in blocks:
            for key,value in b['counts'].items(): counts[key]=counts.get(key,0)+value
        if (not conditions.get('gpu_experiment', {}).get('selection', False) and
                any(i in gpu_passes.get('SelectionMask', {}) for i in ids)):
            rejected_windows.append(dict(first_id=min(ids), last_id=max(ids),
                reason='Unexpected selection overlay in unselected benchmark'))
            continue
        results.append(dict(first_id=min(ids), last_id=max(ids), samples=len(run),
            seconds=sum(row[0] for row in rows)/1000,
            actual_fps=1000*len(rows)/sum(row[0] for row in rows), stages_ms=stages,
            gpu_execute_ms=percentile([gpu[i] for i in ids if i in gpu]),
            gpu_pass_ms={name:percentile([entries[i] for i in ids if i in entries])
                         for name,entries in gpu_passes.items()},
            counter_frames=counter_frames, counters_per_frame={k:v/counter_frames for k,v in counts.items()} if counter_frames else {}))
    resources = json.loads((folder/'resources.json').read_text(encoding='utf-8-sig'))
    peaks = {}
    for key in ('cpu_percent','working_set_mib','peak_working_set_mib','private_mib','process_vram_mib','board_vram_mib'):
        values = [s[key] for s in resources['samples'] if s.get(key) is not None]
        peaks[key] = max(values) if values else None
    return dict(valid_windows=len(results), windows=results, total_cpu_frames=len(frames),
        rejected_windows=rejected_windows,
        total_gpu_samples=len(gpu), loading_frames=sum(bool(f & 1) for _, f, _ in frames.values()),
        resize_frames=sum(bool(f & 2) for _, f, _ in frames.values()), resource_peaks=peaks,
        load_events=events, counter_windows=counters,
        caveat='Three contiguous 60s subwindows per process after 30s warmup; not three independent cold starts. Memory peaks cover whole process including load; VRAM is sampled, board VRAM includes other processes.')

if __name__ == '__main__':
    parser=argparse.ArgumentParser()
    parser.add_argument('folder', type=Path)
    args=parser.parse_args()
    result=analyze(args.folder)
    (args.folder/'summary.json').write_text(json.dumps(result,ensure_ascii=False,indent=2),encoding='utf-8')
    print(json.dumps({k:v for k,v in result.items() if k != 'counter_windows'},ensure_ascii=False,indent=2))
