"""Analyze saved native VCD markers. UART collector time is a separate method."""
import argparse,bisect,collections,csv,hashlib,json,re,statistics
from pathlib import Path

def summary(values):
    return {'n':len(values),'min':min(values) if values else None,'avg':statistics.mean(values) if values else None,'max':max(values) if values else None}

def analyze(path, until_ms=None, archive_n=None):
    names={};edges={};t=0;scale=None
    with path.open() as stream:
        for line in stream:
            if line.startswith('$timescale'):
                match=re.search(r'(\d+)\s*(ns|us|ms|ps)',line)
                if match:scale=int(match[1])*{'ps':.001,'ns':1,'us':1000,'ms':1000000}[match[2]]
            elif line.startswith('$var'):
                x=line.split();names[x[3]]=x[4];edges[x[4]]=[]
            elif line.startswith('#'):t=int(line[1:])
            elif line[:1] in ('0','1') and line[1:].strip() in names:
                name=names[line[1:].strip()];v=int(line[0])
                if not edges[name] or edges[name][-1][1]!=v:edges[name].append((t,v))
    assert scale is not None,'Unsupported/missing VCD timescale'
    edges={k:[(stamp*scale,value) for stamp,value in values] for k,values in edges.items()}
    file_end=t*scale
    last_edges={k:values[-1][0] if values else None for k,values in edges.items()}
    end=min(file_end,until_ms*1000000) if until_ms is not None else file_end
    edges={k:[x for x in values if x[0]<=end] for k,values in edges.items()}
    def pulses(name):
        values=edges.get(name,[])
        return [(start,stop) for (start,high),(stop,low) in zip(values,values[1:]) if high and not low and start>0]
    adc=[stamp for stamp,v in edges.get('ADC',edges.get('ADC_MARKER',[])) if v]
    contacts=edges.get('CONTACT',[]);contact_times=[stamp for stamp,v in contacts]
    archive=pulses('ARCHIVE') or pulses('FLASH')
    archive_starts=[a for a,b in archive]
    reactions=[]
    for stamp,value in edges.get('REACTION',[]):
        if stamp<=0:continue
        index=bisect.bisect_right(contact_times,stamp)-1
        if index<0 or contacts[index][1]!=(0 if value else 1):continue
        ct=contacts[index][0];a=bisect.bisect_right(archive_starts,ct)-1
        reactions.append({'contact_ns':ct,'reaction_ns':stamp,'open':bool(value),'latency_ms':(stamp-ct)/1e6,'contact_during_archive':a>=0 and archive[a][0]<=ct<archive[a][1]})
    tick=pulses('TICK');notify=pulses('NOTIFY');pendsv=pulses('PENDSV')
    # Count every externally stable transition, including absent responses.
    # The initial logic level is not an event; a trailing partial debounce is excluded.
    expected=[]
    for index,(stamp,value) in enumerate(contacts):
        stop=contacts[index+1][0] if index+1<len(contacts) else end
        if stamp<=0 or stop-stamp<40000000:continue
        matched=[r for r in reactions if r['contact_ns']==stamp]
        expected.append({'contact_ns':stamp,'stable_until_ns':stop,'open':not bool(value),
                         'reaction_count':len(matched),
                         'latency_ms':matched[0]['latency_ms'] if matched else None})
    active_start=tick[0][0] if tick else 0
    active_end=edges['TICK'][-1][0] if tick else end
    active_duration=active_end-active_start
    timeline=[];task_totals=collections.Counter()
    if all(name in edges for name in ('TASK0','TASK1','TASK2')):
        transitions=collections.defaultdict(dict)
        for bit in range(3):
            for stamp,value in edges['TASK'+str(bit)]:transitions[stamp][bit]=value
        current=[0,0,0];last=0;previous_id=0
        for stamp,changes in sorted(transitions.items()):
            for bit,value in changes.items():current[bit]=value
            task_id=sum(value<<bit for bit,value in enumerate(current))
            if task_id!=previous_id:
                begin,stop=max(last,active_start),min(stamp,active_end)
                if stop>begin:
                    timeline.append((begin,stop,previous_id));task_totals[previous_id]+=stop-begin
                last=stamp;previous_id=task_id
        begin,stop=max(last,active_start),active_end
        if stop>begin:timeline.append((begin,stop,previous_id));task_totals[previous_id]+=stop-begin
        with path.with_suffix('.tasks.csv').open('w') as stream:
            writer=csv.writer(stream);writer.writerow(['start_ns','end_ns','task_id']);writer.writerows(timeline)
    result={'vcd':str(path),'sha256':hashlib.sha256(path.read_bytes()).hexdigest(),'timescale_ns':scale,'last_ns':end,'file_end_ns':file_end,'file_last_edge_ns':last_edges,'analysis_until_ms':until_ms,'edge_counts':{k:len(v) for k,v in edges.items()},
            'adc_period_ms':summary([(b-a)/1e6 for a,b in zip(adc,adc[1:])]),'contact_to_reaction_ms':summary([x['latency_ms'] for x in reactions]),
            'contact_during_archive_ms':summary([x['latency_ms'] for x in reactions if x['contact_during_archive']]),'reaction_over_60ms':sum(x['latency_ms']>60 for x in reactions),'reactions':reactions,
            'eligible_contact_edges':len(expected),'missing_contact_reactions':sum(not x['reaction_count'] for x in expected),
            'eligible_contact_results':expected,
            'archive_marker_us':summary([(b-a)/1000 for a,b in archive]),'tick_marker_us':summary([(b-a)/1000 for a,b in tick]),
            'active_start_ns':active_start,'active_end_ns':active_end,'active_duration_ns':active_duration,
            'tick_marker_fraction_pct':100*sum(b-a for a,b in tick)/active_duration if active_duration and tick else None,'notify_path_us':summary([(b-a)/1000 for a,b in notify]),
            'task_marker_ns':dict(task_totals),'task_segments':len(timeline),
            'pendsv_marker_us':summary([(b-a)/1000 for a,b in pendsv]),
            'archive_first_n_us':summary([(b-a)/1000 for a,b in archive[:archive_n]]) if archive_n is not None else None,
            'archive_first_n_requested':archive_n,
            'method_limits':['VCD uses simulator clock; no host-time conversion.','TASK markers include ISR time in the interrupted task, as do kernel run-time stats.','TICK marker brackets the C FreeRTOS tick handler; exception entry/exit and PendSV are excluded.','NOTIFY high-to-low brackets the wakeup path including API, scheduling and marker overhead; it is not isolated assembly context-switch cost.','Contact latency starts at the last external stable edge and includes the required 40 ms debounce.','End timestamp alone does not validate an hour S2: collector continuity and sparse marker intervals must agree.']}
    result['method_limits'].append('PENDSV (diagnostic image only) brackets software save/schedule/restore plus exit-marker overhead; hardware exception entry/exit and final BX are excluded.')
    path.with_suffix('.metrics.json').write_text(json.dumps(result,indent=2)+'\n')
    return result

if __name__=='__main__':
    parser=argparse.ArgumentParser();parser.add_argument('vcd',type=Path);parser.add_argument('--until-ms',type=int);parser.add_argument('--archive-n',type=int);args=parser.parse_args();result=analyze(args.vcd,args.until_ms,args.archive_n)
    print(json.dumps({k:v for k,v in result.items() if k not in ['reactions','method_limits']},indent=2))
