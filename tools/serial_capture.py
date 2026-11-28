"""Capture actual Wokwi RFC2217 UART. Host timestamps are provenance, not MCU timing."""
import argparse,datetime,hashlib,json,os,sys,time
from pathlib import Path
import serial

p=argparse.ArgumentParser()
p.add_argument('--port',type=int,default=43624)
p.add_argument('--seconds',type=float,default=180)
p.add_argument('--name',required=True)
p.add_argument('--elf',type=Path,default=Path('firmware/build/firmware.elf'))
p.add_argument('--send',action='append',default=[],help='seconds:text, measured from connection')
a=p.parse_args()
root=Path(__file__).resolve().parents[1];dest=root/'docs/metrics/lab3';dest.mkdir(exist_ok=True)
raw=dest/(a.name+'.uart.raw');log=dest/(a.name+'.uart.log');meta=dest/(a.name+'.capture.json')
if raw.exists() or log.exists():raise SystemExit('Output already exists')
schedule=sorted((float(s.split(':',1)[0]),s.split(':',1)[1]) for s in a.send)
started=time.monotonic();connection=None
while time.monotonic()-started<60:
    try:
        connection=serial.serial_for_url(f'rfc2217://127.0.0.1:{a.port}',baudrate=115200,timeout=0.2)
        break
    except (serial.SerialException,OSError):time.sleep(0.2)
if connection is None:raise SystemExit('No RFC2217 server appeared within 60s')
t0=time.monotonic();record={'pid':os.getpid(),'utc_start':datetime.datetime.now(datetime.timezone.utc).isoformat(),
 'url':f'rfc2217://127.0.0.1:{a.port}','baud':115200,'command':sys.argv,
 'elf':str(a.elf.resolve()),'elf_sha256':hashlib.sha256(a.elf.read_bytes()).hexdigest(),
 'build_header':(root/'firmware/build_id.h').read_text().strip(),'sent':[],'complete':False}
meta.write_text(json.dumps(record,indent=2));print('CONNECTED pid='+str(os.getpid()),flush=True)
pending=b''
try:
    with raw.open('wb') as r,log.open('w',buffering=1) as out:
        while time.monotonic()-t0<a.seconds:
            now=time.monotonic()-t0
            while schedule and schedule[0][0]<=now:
                _,text=schedule.pop(0);connection.write(text.encode('ascii'))
                record['sent'].append({'host_elapsed_s':now,'text':text});print('SENT '+repr(text),flush=True)
            data=connection.read(4096)
            if not data:continue
            r.write(data);r.flush();pending+=data
            while b'\n' in pending:
                line,pending=pending.split(b'\n',1);line=line.decode('utf8',errors='replace').rstrip('\r');out.write(line+'\n')
                if line.startswith(('STAT ','REACT','EVENT','DIAG','DrawerLog','SELFTEST','ARCHIVE','REG ','HAL ','SCAN ','RECOVER','STOP','READY')):print(line,flush=True)
        if pending:out.write(pending.decode('utf8',errors='replace'))
        record['complete']=True
except KeyboardInterrupt:record['interrupted']=True
finally:
    connection.close();record['host_duration_s']=time.monotonic()-t0
    record['utc_end']=datetime.datetime.now(datetime.timezone.utc).isoformat()
    if raw.exists():record['raw_sha256']=hashlib.sha256(raw.read_bytes()).hexdigest()
    meta.write_text(json.dumps(record,indent=2));print('CLOSED '+str(meta),flush=True)
