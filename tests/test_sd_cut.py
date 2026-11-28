"""Cold-boot the actual QP actors after three interruption points in a file-backed card."""
from pathlib import Path
import hashlib, json, os, re, struct, subprocess, sys, zlib
root=Path(sys.argv[1]);root.mkdir(parents=True,exist_ok=True)
binary=Path(__file__).resolve().parent/'build/test_qp_product'
seed=bytearray(b'\xff'*(64*512))
for seq in range(1,8):
    words=[0x334c5244,seq,seq*100,1,0]+[0]*7+[1,0]
    body=struct.pack('<14I',*words)
    seed[(seq-1)*512:(seq-1)*512+64]=body+struct.pack('<II',zlib.crc32(body),0x434f4d33)
def inspect(data):
    records=[]
    for i in range(64):
        e=data[i*512:i*512+64];w=struct.unpack('<16I',e)
        if w[0]==0x334c5244 and w[15]==0x434f4d33 and w[14]==zlib.crc32(e[:56]):records.append(w[1])
    return sorted(records)
summary=[]
for point in (1,128,514):
    p=root/f'cut-{point}';p.mkdir(exist_ok=True)
    image=p/'card.img';image.write_bytes(seed)
    stop=subprocess.run([binary,image],env={**os.environ,'POWER_CUT_BYTE':str(point)},capture_output=True,timeout=8)
    (p/'before.uart').write_bytes(stop.stdout);assert stop.returncode==86
    state=image.read_bytes();(p/'at-cut.img').write_bytes(state)
    prior=inspect(state)
    assert prior==list(range(1,8 if point<64 else 9))
    complete=subprocess.run([binary,image],capture_output=True,timeout=8,check=True)
    data=complete.stdout.decode();(p/'recovered.uart').write_bytes(complete.stdout)
    header=re.search(r'ARCHIVE boot=(\d+) recovered=(\d+) rejected=(\d+) next=(\d+)',data)
    assert header and int(header[2])==len(prior) and int(header[1])==(2 if point==1 else 3)
    assert int(header[3])==int(point==1)
    assert inspect(image.read_bytes())==list(range(1,len(prior)+8))
    summary.append(dict(cut_bytes=point,valid_at_cut=prior,boot_header=header[0],media_sha256=hashlib.sha256(state).hexdigest()))
(root/'result.json').write_text(json.dumps(summary,indent=2)+'\n')
print('PASS interrupted SD byte streams at 1/128/514; CRC-valid prefixes, independent cold restarts, monotone new records')
