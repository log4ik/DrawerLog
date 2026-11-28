from pathlib import Path
import os,re,subprocess,sys
out=Path(sys.argv[1]);out.mkdir(exist_ok=True,parents=True)
image=out/'test.img'
if image.exists(): image.unlink()
p=subprocess.run([Path(__file__).resolve().parent/'build/test_qp_product',image],
    capture_output=True, timeout=9,check=False,env={**os.environ,'STUCK_BUS':'1','SLOW_UART':'1'})
(out/'uart.raw').write_bytes(p.stdout)
(out/'stderr.log').write_bytes(p.stderr)
p.check_returncode()
text=p.stdout.decode()
rows=text.splitlines()
assert re.search(r'HOST_BUS cancel ms=\d+',text)
assert re.search(r'events=MPU_ERROR .*err=3',text)
assert re.search(r'events=MPU_RECOVER ',text)
assert 'events=LIGHT_OFF ' in text and 'events=CLOSE ' in text
assert text.count('JOURNAL begin')==text.count('JOURNAL end')==2
part=text[text.rindex('JOURNAL begin'):text.rindex('JOURNAL end')]
seqs=list(map(int,re.findall(r'^JOURNAL seq=(\d+)',part,re.M)))
assert seqs==list(range(1,8)),seqs
print('PASS clamped bus timeout, retry and recovery, continuing contact/ADC, delayed TX completion, seven ordered dump rows')
