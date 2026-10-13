#!/usr/bin/env python3
"""Decode actual VCD edges and export timing/byte evidence, without synthesizing signals."""
import hashlib
import itertools
import json
from pathlib import Path
import statistics
import sys

def read_vcd(path):
    names, values, edges = {}, {}, []
    time = 0
    for line in path.read_text().splitlines():
        if line.startswith('$var '):
            p = line.split(); names[p[3]] = p[4]
        elif line.startswith('#'):
            time = int(line[1:])
        elif line and line[0] in '01' and line[1:] in names:
            name = names[line[1:]]; value = int(line[0])
            if values.get(name) != value:
                edges.append((time, name, value)); values[name] = value
    return edges

def analyze(path):
    edges = read_vcd(path)
    scl, sda = 1, 1
    segments, current, bits, bit_times = [], None, [], []
    rises, markers = [], []
    for time, group in itertools.groupby(edges, key=lambda e:e[0]):
        updates = {name:value for _,name,value in group}
        nscl, nsda = updates.get('SCL',scl), updates.get('SDA',sda)
        if updates.get('ADC_MARKER') == 1: markers.append(time)
        if scl and nscl and sda != nsda:
            if sda == 1:
                if current: segments.append(current)
                current = {'start_ns': time, 'bytes': [], 'stop_ns': None}
            else:
                if current:
                    current['stop_ns'] = time; segments.append(current); current = None
            bits, bit_times = [], []
        if scl == 0 and nscl == 1:
            rises.append(time)
            if current:
                bits.append(nsda); bit_times.append(time)
                if len(bits) == 9:
                    byte = sum(bit << (7-i) for i,bit in enumerate(bits[:8]))
                    current['bytes'].append({'value': byte, 'hex': f'{byte:02X}',
                        'bits': ''.join(map(str,bits[:8])), 'ack': bits[8] == 0,
                        'first_bit_ns': bit_times[0], 'last_bit_ns': bit_times[7], 'ack_ns': time})
                    bits, bit_times = [], []
        scl, sda = nscl, nsda
    bursts, nacks = [], []
    for i, s in enumerate(segments):
        b = s['bytes']
        if b and not b[0]['ack']: nacks.append(s)
        if len(b) == 2 and b[0]['value'] == 0xD0 and b[1]['value'] == 0x3B and i+1 < len(segments):
            read = segments[i+1]
            rb = read['bytes']
            if len(rb) == 15 and rb[0]['value'] == 0xD1 and read['stop_ns']:
                bursts.append({'start_ns': s['start_ns'], 'stop_ns': read['stop_ns'],
                    'duration_ms': (read['stop_ns']-s['start_ns'])/1e6,
                    'data': [x['value'] for x in rb[1:]]})
    periods = [(b-a)/1e3 for a,b in zip(rises,rises[1:]) if 5000 < b-a < 2_000_000]
    return {'file': path.name, 'sha256': hashlib.sha256(path.read_bytes()).hexdigest(),
        'timescale_ns': 1, 'segments': segments, 'bursts': bursts,
        'address_nacks': nacks, 'scl_median_period_us': statistics.median(periods) if periods else None,
        'burst_start_intervals_ms': [(b['start_ns']-a['start_ns'])/1e6 for a,b in zip(bursts,bursts[1:])],
        'adc_start_intervals_ms': [(b-a)/1e6 for a,b in zip(markers,markers[1:])],
        'adc_markers': markers}

if __name__ == '__main__':
    p = Path(sys.argv[1]); result = analyze(p)
    out = p.with_suffix('.analysis.json');out.write_text(json.dumps(result,indent=2)+'\n')
    summary = {k:v for k,v in result.items() if k not in ('segments','bursts','adc_markers','adc_start_intervals_ms','burst_start_intervals_ms','address_nacks')}
    summary.update(bursts=len(result['bursts']), address_nacks=len(result['address_nacks']))
    print(json.dumps(summary,indent=2))
