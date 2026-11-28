"""Decode actual TX/GPIO edges; compare firmware clocks to independent VCD time."""
import argparse,bisect,hashlib,json,re,statistics
from pathlib import Path
p=argparse.ArgumentParser();p.add_argument('vcd',type=Path);a=p.parse_args()
names={};edges={};t=0
for line in a.vcd.open():
    if line.startswith('$var'):
        x=line.split();names[x[3]]=x[4];edges[x[4]]=[]
    elif line.startswith('#'):t=int(line[1:])
    elif line[:1] in ('0','1') and line[1:].strip() in names:
        name=names[line[1:].strip()];v=int(line[0])
        if not edges[name] or edges[name][-1][1]!=v:edges[name].append((t,v))
tx=edges['TX'];times=[x[0] for x in tx];bit=1e9/115200
def value(ns):
    pos=bisect.bisect_right(times,ns)-1
    return tx[pos][1] if pos>=0 else 1
decoded=[];errors=[];i=1
while i<len(tx):
    start,v=tx[i]
    if v or tx[i-1][1]!=1:i+=1;continue
    byte=sum(value(start+(b+1.5)*bit)<<b for b in range(8))
    if value(start+9.5*bit)==1:
        decoded.append((start,byte));i=bisect.bisect_left(times,start+9.8*bit)
    else:errors.append(start);i+=1
lines=[];current=[];line_start=0
for ns,byte in decoded:
    if not current:line_start=ns
    if byte==10:
        lines.append({'start_ns':line_start,'end_ns':ns,'text':bytes(current).decode('utf8',errors='replace').rstrip('\r')});current=[]
    else:current.append(byte)
base=a.vcd.with_suffix('');base.with_suffix('.decoded-uart.json').write_text(json.dumps(lines,ensure_ascii=False,indent=2))
base.with_suffix('.decoded-uart.txt').write_text('\n'.join(f"{x['start_ns']/1e9:.9f} {x['text']}" for x in lines)+'\n')
def summary(v):return {'n':len(v),'min':min(v) if v else None,'avg':statistics.mean(v) if v else None,'max':max(v) if v else None}
state=[];react=[];load=[];imu_stat=None
for l in lines:
    m=re.match(r'STATE ms=(\d+)',l['text'])
    if m:state.append((int(m[1]),l['start_ns']))
    m=re.match(r'REACT seq=(\d+) edge_us=(\d+) latency_us=(\d+)',l['text'])
    if m:react.append({'seq':int(m[1]),'edge_us':int(m[2]),'latency_us':int(m[3]),'uart_start_ns':l['start_ns']})
    m=re.match(r'LOAD useful_fg_us=(\d+) window_us=(\d+)',l['text'])
    if m:load.append((int(m[2]),l['start_ns']))
    if l['text'].startswith('STAT name=imu_sample '):
        imu_stat={k:int(v) for k,v in re.findall(r'(n|min_us|avg_us|max_us)=(\d+)',l['text'])}
differences=[]
for (ms0,ns0),(ms1,ns1) in zip(state,state[1:]):differences.append((ns1-ns0)/1e6-(ms1-ms0))
adc=[ns for ns,v in edges.get('ADC_MARKER',edges.get('ADC',[])) if v==1]
latencies=[]
for ns,v in edges['REACTION']:
    if ns==0:continue
    contact=[(ct,cv) for ct,cv in edges['CONTACT'] if ct<ns and cv==(0 if v else 1)]
    if contact:latencies.append({'reaction_ns':ns,'open':bool(v),'contact_ns':contact[-1][0],'latency_us':(ns-contact[-1][0])/1e3})
flash=edges.get('FLASH',edges.get('ARCHIVE',[]));widths=[]
for (ns,v),(end,nv) in zip(flash,flash[1:]):
    if v==1 and nv==0:widths.append((end-ns)/1e3)
load_error=[(load[i][1]-load[i-1][1])/1e3-load[i][0] for i in range(1,len(load))]
burst_comparison=None
analysis=a.vcd.with_suffix('.analysis.json')
if imu_stat and analysis.exists():
    # Successful regular bursts only. Pilot has no NACK or diagnostic requests.
    parsed=json.loads(analysis.read_text());subset=parsed['bursts'][:imu_stat['n']]
    durations=[x['duration_ms']*1000 for x in subset]
    burst_comparison={'firmware':imu_stat,'first_n_vcd_bursts':summary(durations),
        'max_difference_us':max(durations)-imu_stat['max_us'] if durations else None,
        'interpretation':'Same successful burst population by order; firmware has 1ms quantization, VCD includes wire START/STOP.'}
result={'file':str(a.vcd),'sha256':hashlib.sha256(a.vcd.read_bytes()).hexdigest(),'vcd_end_ns':t,
 'timescale':'1ns','edge_counts':{k:len(v) for k,v in edges.items()},'uart_bytes':len(decoded),'uart_framing_errors':errors,
 'state_count':len(state),'first_state':state[0] if state else None,'last_state':state[-1] if state else None,
 'state_clock_interval_error_ms':summary(differences),
 'load_window_vs_vcd_interval_error_us':summary(load_error),
 'burst_duration_two_methods':burst_comparison,
 'adc_period_ms':summary([(b-a)/1e6 for a,b in zip(adc,adc[1:])]),
 'react_firmware':react,'contact_to_reaction_vcd':latencies,'flash_marker_width_us':summary(widths),
 'note':'VCD digital simulation time is independent of firmware time; UART line starts include formatting/queue delay.'}
base.with_suffix('.clock.json').write_text(json.dumps(result,ensure_ascii=False,indent=2)+'\n');print(json.dumps(result,ensure_ascii=False,indent=2))
