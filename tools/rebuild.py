#!/usr/bin/env python3
"""Run two clean builds at the same container path and compare real artifacts."""
import datetime
import hashlib
import json
from pathlib import Path
import shutil
import subprocess

root = Path(__file__).resolve().parents[1]
out = root / 'docs/lab1/evidence'
out.mkdir(parents=True, exist_ok=True)
records = []
for run in (1, 2):
    started = datetime.datetime.now(datetime.timezone.utc).isoformat()
    with (out / f'clean-build-{run}.log').open('w') as log:
        log.write(f'Actual start UTC: {started}\n')
        log.flush()
        subprocess.run(['make', 'clean'], cwd=root, stdout=log, stderr=subprocess.STDOUT, check=True)
        subprocess.run(['make', 'build'], cwd=root, stdout=log, stderr=subprocess.STDOUT, check=True)
    row = {'run': run, 'actual_start_utc': started, 'sha256': {}}
    for ext in ('elf', 'hex', 'bin'):
        p = root / f'firmware/build/firmware.{ext}'
        row['sha256'][ext] = hashlib.sha256(p.read_bytes()).hexdigest()
        if run == 1:
            shutil.copy2(p, out / f'lab1.{ext}')
    records.append(row)
assert records[0]['sha256'] == records[1]['sha256'], 'Clean artifacts differ'
(out / 'reproducibility.json').write_text(json.dumps(records, indent=2) + '\n')
print(json.dumps(records, indent=2))
