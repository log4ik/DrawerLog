#!/usr/bin/env python3
"""Collect the isolated RTOS diagnostics; stimuli follow observed UART markers."""
import argparse
import datetime
import hashlib
import json
from pathlib import Path
import re
import time
from lab4_collect import atomic_json, stand_input_hashes, digest


def assess(lines, kind):
    fatal = [line for line in lines if 'FATAL ' in line]
    if kind == 'stack-control':
        observed = [line for line in lines if line.startswith('BENCH STACK_CONTROL')]
        return {'valid': any('guard_corrupt=0' in line and 'progress=1' in line and int(re.search(r'used_bytes=(\d+)', line).group(1)) > 128 for line in observed), 'observed': observed, 'fatal': fatal}
    if kind == 'stack-on': return {'valid': any('FATAL stack-overflow' in line for line in fatal), 'fatal': fatal}
    if kind == 'heap': return {'valid': any('FATAL heap-exhausted' in line for line in fatal), 'fatal': fatal}
    if kind == 'stack-off':
        observed = [line for line in lines if line.startswith('BENCH STACK')]
        return {'valid': any('check=0' in line and 'guard_corrupt=1' in line and 'progress=1' in line for line in observed), 'observed': observed, 'fatal': fatal}
    result = {'fatal': fatal}
    for name, prefix in [('notify', 'BENCH NOTIFY'), ('isr', 'BENCH ISR i='), ('mutex', 'BENCH INVERSION kind=mutex'), ('binary', 'BENCH INVERSION kind=binary')]:
        values = [int(re.search(r'(?:latency|wait)_us=(\d+)', line).group(1)) for line in lines if line.startswith(prefix)]
        result[name] = {'count': len(values), 'min_us': min(values) if values else None,
                        'avg_us': sum(values)/len(values) if values else None, 'max_us': max(values) if values else None}
    result['starvation'] = [line for line in lines if line.startswith('BENCH STARVE')]
    result['queue'] = [line for line in lines if line.startswith('BENCH QUEUE')]
    result['valid'] = not fatal and all(result[key]['count'] == 30 for key in ['notify', 'isr', 'mutex', 'binary']) and len(result['starvation']) == 1 and len(result['queue']) == 1
    return result


def main():
    parser = argparse.ArgumentParser(); parser.add_argument('stand', type=Path); parser.add_argument('--port', type=int, required=True)
    parser.add_argument('--kind', choices=['os', 'stack-control', 'stack-on', 'stack-off', 'heap'], required=True); args = parser.parse_args()
    import serial
    identity = json.loads((args.stand/'identity.json').read_text())
    if digest(args.stand/'firmware.elf') != identity['elf_sha256']: raise SystemExit('ELF identity mismatch')
    image = (args.stand/'firmware.elf').read_bytes(); offset = image.find(b'DrawerLog lab')
    if offset < 0: raise SystemExit('ELF boot banner missing')
    expected_banner = image[offset:image.index(b'\0', offset)].decode('ascii').strip()
    input_hashes = stand_input_hashes(args.stand)
    raw = args.stand/'uart.raw'; lines = []; buffer = b''; connection = None; sent = 0
    if raw.exists(): raise SystemExit('refusing to overwrite run')
    start = time.monotonic()
    try:
        while connection is None and time.monotonic()-start < 600:
            try: connection = serial.serial_for_url(f'rfc2217://127.0.0.1:{args.port}', baudrate=115200, timeout=0.5)
            except (serial.SerialException, OSError): time.sleep(0.1)
        if connection is None: raise RuntimeError('no serial connection')
        with raw.open('xb', buffering=0) as output:
            done = False
            while not done and time.monotonic()-start < 900:
                chunk = connection.read(4096); output.write(chunk); buffer += chunk
                while b'\n' in buffer:
                    line, buffer = buffer.split(b'\n', 1); text = line.decode('ascii', errors='replace').strip(); lines.append(text)
                    if text.startswith('BENCH ISR_READY') or (text.startswith('BENCH ISR i=') and sent < 30):
                        connection.write(b'x'); sent += 1
                    if text == 'BENCH DONE' or 'FATAL ' in text: done = True
        result = assess(lines, args.kind)
    except Exception as exc: result = {'valid': False, 'error': type(exc).__name__ + ': ' + str(exc)}
    finally:
        if connection: connection.close()
    observed_banners = [line for line in lines if line.startswith('DrawerLog ')]
    result['observed_banners'] = observed_banners
    result['expected_banner'] = expected_banner
    result['boot_identity_valid'] = observed_banners == [expected_banner]
    result['valid'] = result['valid'] and result['boot_identity_valid']
    result.update(kind=args.kind, sent_isr_bytes=sent,
                  input_sha256=input_hashes, collector_sha256=digest(Path(__file__)),
                  elf_sha256=hashlib.sha256((args.stand/'firmware.elf').read_bytes()).hexdigest(),
                  raw_sha256=hashlib.sha256(raw.read_bytes()).hexdigest() if raw.exists() else None,
                  finished_utc=datetime.datetime.now(datetime.timezone.utc).isoformat(), vcd_audit='pending_Stop_and_export')
    atomic_json(args.stand/'OS.result.json', result)
    return 0 if result['valid'] else 1


if __name__ == '__main__': raise SystemExit(main())
