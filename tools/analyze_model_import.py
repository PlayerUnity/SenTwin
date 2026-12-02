"""Derive import phase summaries from authoritative CLI stdout, not synthetic data."""
import argparse
import json
import re
from pathlib import Path
from analyze_model_baseline import percentile

def analyze(folder):
    metadata=json.loads((folder/'imports.json').read_text(encoding='utf-8-sig'))
    rows=[]
    for run in metadata['runs']:
        lines=(folder/f"run-{run['run']}.log").read_text(encoding='utf-8-sig').splitlines()
        matches=[line for line in lines if line.startswith('IMPORT_TIMING ')]
        if run['exit_code'] or len(matches)!=1: raise ValueError('Invalid import run')
        phases={key:float(value) for key,value in re.findall(r'([A-Za-z_]+)=([0-9.eE+-]+)',matches[0])}
        if not all(key in phases for key in ('ParseMs','ConvertMs','WriteMs','VerifyMs')): raise ValueError('Missing phases')
        rows.append(dict(run=run['run'],phases=phases,process_wall_seconds=run['wall_seconds'],
            peak_private_mib=run['peak_private_mib'],peak_working_set_mib=run['peak_working_set_mib']))
    return dict(samples=len(rows),runs=rows,phases_ms={key:percentile([r['phases'][key] for r in rows])
        for key in rows[0]['phases'] if key.endswith('Ms')},
        source='Original run-N.log IMPORT_TIMING lines; retained imports.json contains an earlier collector regex defect; raw stdout remains authoritative.')

if __name__=='__main__':
    parser=argparse.ArgumentParser();parser.add_argument('folder',type=Path);args=parser.parse_args()
    result=analyze(args.folder)
    (args.folder/'import-summary.json').write_text(json.dumps(result,ensure_ascii=False,indent=2),encoding='utf-8')
    print(json.dumps(result,ensure_ascii=False,indent=2))
