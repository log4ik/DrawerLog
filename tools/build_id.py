"""Content fingerprint, including uncommitted firmware, without relying on timestamps."""
from pathlib import Path
import hashlib
root = Path(__file__).resolve().parents[1]
h = hashlib.sha256()
for p in sorted((root / 'firmware').rglob('*')):
    if not p.is_file() or 'build' in p.parts or p.name == 'build_id.h':
        continue
    h.update(str(p.relative_to(root)).encode()); h.update(b'\0'); h.update(p.read_bytes())
value = h.hexdigest()
header = root / 'firmware/build_id.h'
text = '#define BUILD_ID "' + value[:16] + '"\n'
if not header.exists() or header.read_text() != text:
    header.write_text(text)
print('SOURCE_SHA256=' + value)
