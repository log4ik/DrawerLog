from pathlib import Path
import os, re, subprocess, sys, tempfile, zlib, struct
raw=Path(sys.argv[1]) if len(sys.argv)>1 else Path(tempfile.mkdtemp())
raw.mkdir(exist_ok=True,parents=True)
def simulate(name, image, env=None):
    output = subprocess.run([str(Path(__file__).resolve().parent/'build/test_qp_product'),str(image)],env={**os.environ,**(env or {})},timeout=10,capture_output=True)
    (raw/(name+'.uart')).write_bytes(output.stdout)
    (raw/(name+'.stderr')).write_bytes(output.stderr)
    output.check_returncode()
    text=output.stdout.decode().splitlines()
    assert sum(x.startswith('DrawerLog lab5 ') for x in text)==1
    assert text.count('JOURNAL begin')==text.count('JOURNAL end')==2
    assert any(x.startswith('DIAG addr=0x68 status=0 id=0x68') for x in text)
    assert any(x.startswith('DIAG addr=0x69 status=2') for x in text)
    events=[x for x in text if x.startswith('EVENT ')]
    assert [re.search(r'events=(\S+)',x)[1] for x in events]==['OPEN','CLOSE','LIGHT_ON','SHOCK','MPU_ERROR','LIGHT_OFF','MPU_RECOVER']
    return text
def values(image):
    data=image.read_bytes(); records=[]
    for i in range(64):
        e=data[i*512:i*512+64]; words=struct.unpack('<16I',e)
        if words[0]==0x334c5244 and words[15]==0x434f4d33 and zlib.crc32(e[:56])==words[14]:
            records.append((words[1],words[12]))
    return records
with tempfile.TemporaryDirectory() as d:
    image=Path(d)/'card'
    first=simulate('blank',image)
    assert 'ARCHIVE boot=1 recovered=0 rejected=0 next=0' in first
    assert values(image)==[(i,1) for i in range(1,8)]
    reboot=simulate('cold',image)
    assert 'ARCHIVE boot=2 recovered=7 rejected=0 next=7' in reboot
    first_dump=reboot[reboot.index('JOURNAL begin')+1:reboot.index('JOURNAL end')]
    assert [int(re.search(r'seq=(\d+)',s)[1]) for s in first_dump]==list(range(1,8))
    assert values(image)==[(i,1 if i<=7 else 2) for i in range(1,15)]
    bad=simulate('corrupt',image,{'BAD_READBACK':'1'})
    assert any('archive_ok=0 archive_error=1' in s for s in bad)
    assert len(values(image))==14
    restored=simulate('after-corrupt',image)
    assert 'ARCHIVE boot=3 recovered=14 rejected=1 next=15' in restored
print('PASS four QP host boots, command replies, debounce, lighting, shock, NACK/recovery, ordered dumps, cold restore and failed SD readback')
