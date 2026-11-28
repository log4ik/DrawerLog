"""Summarize actual saved UART. Missing measurements remain absent."""
import argparse
import hashlib
import json
import re
from pathlib import Path
parser=argparse.ArgumentParser()
parser.add_argument('log',type=Path)
args=parser.parse_args(); text=args.log.read_text()
def row(line):
    return {k:int(v) if re.fullmatch(r'-?\d+',v) else v for k,v in re.findall(r'(\w+)=([^\s]+)',line)}
rows=[row(x) for x in text.splitlines()]
states=[x for x in rows if 'ms' in x and 'open' in x and 'count' in x]
health=[x for x in rows if 'stack' in x]
latencies=[x['latency_us'] for x in rows if 'latency_us' in x]
print(json.dumps({'source':str(args.log),'sha256':hashlib.sha256(args.log.read_bytes()).hexdigest(),
    'builds':re.findall(r'build=([^\s]+)',text),'state_count':len(states),
    'last_uptime_ms':max((x['ms'] for x in states),default=None),
    'statistics':[x for x in rows if 'name' in x and 'max_us' in x],
    'last_health':health[-1] if health else None,'contact_events':len(latencies),
    'contact_max_us':max(latencies,default=None),'status':'partial; no implied S3 acceptance'},ensure_ascii=False,indent=2))
