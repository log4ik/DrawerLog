"""Content fingerprint, including uncommitted firmware, without relying on timestamps."""
from pathlib import Path
import hashlib
import argparse
parser = argparse.ArgumentParser()
parser.add_argument('--root', type=Path, default=Path(__file__).resolve().parents[1])
root = parser.parse_args().root.resolve()
h = hashlib.sha256()
for p in sorted((root / 'firmware').rglob('*')):
    if not p.is_file() or any(part.startswith('build') for part in p.relative_to(root / 'firmware').parts[:-1]) or p.name in {'build_id.h', '-fstack-usage'} or p.suffix in {'.o', '.d', '.su', '.lst', '.elf', '.hex', '.bin', '.map'}:
        continue
    h.update(str(p.relative_to(root)).encode()); h.update(b'\0'); h.update(p.read_bytes())
value = h.hexdigest()
header = root / 'firmware/build_id.h'
text = '#define BUILD_ID "' + value[:16] + '"\n'
if not header.exists() or header.read_text() != text:
    header.write_text(text)
print('SOURCE_SHA256=' + value)
