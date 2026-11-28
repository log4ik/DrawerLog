"""Build an exact archived DrawerLog baseline, retaining its original ELF."""
from pathlib import Path
import hashlib, subprocess, sys, tarfile
variants = {
    'lab3-original': ('f0ee628496cb9c4d', '', 'build', '8e842d7996ecf2e02c533a8ac4ab4e72b7a02bfd0a1c6d6d49341da995d2006c'),
    'lab3-comparison': ('ca7274eff3f824a6', '', 'build', 'b5893290fc0d1db181bcc27457848fe03c76a438ddce80b5d60ae59930bed2e9'),
    'lab4': ('32476477e89577a5', 'rtos1000/', 'build-rtos-1000', '7ff950e50e8b1ab1d85b26117fe4fbb193d8621e630f8e8b57507a6fe46e053c'),
}
variant = sys.argv[1]
source, prefix, directory, expected = variants[variant]
root = Path(__file__).resolve().parents[1]
dest = root/'baseline'/'build'/variant
with tarfile.open(root/'baseline'/(variant+'.tar.gz')) as tar:
    for member in tar.getmembers():
        if not member.isfile() or not member.name.startswith(prefix+'firmware/'):
            continue
        path = dest/member.name.removeprefix(prefix)
        if not path.resolve().is_relative_to(dest):
            raise ValueError(member.name)
        path.parent.mkdir(parents=True, exist_ok=True)
        contents = tar.extractfile(member).read()
        if not path.exists() or path.read_bytes() != contents:
            path.write_bytes(contents)
header = dest/'firmware/build_id.h'
value = '#define BUILD_ID "'+source+'"\n'
if not header.exists() or header.read_text() != value:
    header.write_text(value)
cmd=['docker','run','--rm','-v',str(dest)+':/workspace','-w','/workspace',sys.argv[2],
     'make','-j4','-C','firmware','all','BUILD_DIR='+directory]
if variant=='lab4':
    cmd += ['RTOS=1','TICK_HZ=1000']
subprocess.run(cmd, check=True)
elf = dest/'firmware'/directory/'firmware.elf'
actual = hashlib.sha256(elf.read_bytes()).hexdigest()
print(variant,actual,'expected',expected)
if actual != expected:
    raise SystemExit('The ELF differs from the measured baseline.')
