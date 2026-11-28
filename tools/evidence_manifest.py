"""Record exact local build inputs and evidence; never rename old evidence."""
from pathlib import Path
import datetime
import hashlib
import json
import subprocess
root=Path(__file__).resolve().parents[1]
def sha(path): return hashlib.sha256(path.read_bytes()).hexdigest()
def git(*args): return subprocess.check_output(['git',*args],cwd=root,text=True).strip()
inputs={}
for area in ('firmware','tests','tools'):
    for p in sorted((root/area).rglob('*')):
        if p.is_file() and not any(x in p.parts for x in ('build','__pycache__')) and p.name!='build_id.h':
            inputs[str(p.relative_to(root))]=sha(p)
inputs['diagram.json']=sha(root/'diagram.json')
evidence={}
for p in (root/'docs/metrics/lab3').iterdir():
    if p.is_file() and p.name!='manifest.json': evidence[str(p.relative_to(root))]=sha(p)
for p in (root/'firmware/build').glob('firmware.*'):
    if p.suffix in ('.elf','.hex','.bin','.map'): evidence[str(p.relative_to(root))]=sha(p)
data={'created_utc':datetime.datetime.now(datetime.timezone.utc).isoformat(),
      'head':git('rev-parse','HEAD'),'branch':git('branch','--show-current'),
      'source_fingerprint_header':(root/'firmware/build_id.h').read_text().strip(),
      'inputs':inputs,'evidence':evidence,
      'limitations':['Source tree contains uncommitted Lab3 changes.',
                     'Wokwi logs d75dfa and 5a67 are prior instrumented builds, not final S1/S2/S3.',
                     'No physical MCU or own saved Lab3 VCD.',
                     'Host reset/corruption tests are a flash model, not a power-cut measurement.'],
      'build_command':'docker run --rm -v "$PWD:/workspace" -w /workspace drawerlog-build:local make -C firmware all',
      'test_command':'docker run --rm -v "$PWD:/workspace" -w /workspace drawerlog-build:local make -C tests coverage'}
(root/'docs/metrics/lab3/manifest.json').write_text(json.dumps(data,ensure_ascii=False,indent=2)+'\n')
print('Wrote docs/metrics/lab3/manifest.json')
