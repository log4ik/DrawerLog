#!/usr/bin/env python3
"""Single-connection MCU-clock collector. No simulator or GUI control."""
import argparse
import datetime
import hashlib
import json
import os
from pathlib import Path
import re
import time
import tomllib
import urllib.request
import uuid


def atomic_json(path, value):
    temporary = path.with_suffix(path.suffix + '.tmp')
    temporary.write_text(json.dumps(value, ensure_ascii=False, indent=2) + '\n')
    temporary.replace(path)


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def stand_input_hashes(stand):
    config = tomllib.loads((stand/'wokwi.toml').read_text())
    diagram = json.loads((stand/'diagram.json').read_text())
    used = {p['type'][5:] for p in diagram['parts'] if p['type'].startswith('chip-')}
    registered = {p['name']:p['binary'] for p in config.get('chip', [])}
    missing = used - registered.keys()
    if missing: raise ValueError('custom chip missing [[chip]] registration: ' + ','.join(sorted(missing)))
    inputs = [stand/'wokwi.toml', stand/'diagram.json']
    for name in sorted(used):
        binary = stand/registered[name]
        for path in [binary, binary.with_suffix('.json')]:
            if not path.is_file(): raise ValueError('custom chip file missing: ' + str(path))
            inputs.append(path)
        source = binary.with_suffix('.c')
        if source.exists(): inputs.append(source)
    if (stand/'wokwi-api.h').exists(): inputs.append(stand/'wokwi-api.h')
    return {str(path.relative_to(stand)):digest(path) for path in inputs}


class Evidence:
    def __init__(self, expected_banner=None):
        self.expected_banner = expected_banner
        self.times, self.events, self.boots, self.fatal = [], [], [], []
        self.health, self.stats, self.tasks, self.heaps = [], [], [], []
        self.uart_errors = []
        self.dump_started, self.dump_finished = 0, 0

    def line(self, text):
        if text.startswith('DrawerLog '): self.boots.append(text)
        if 'FATAL ' in text: self.fatal.append(text)
        if text.startswith('STATE '):
            match = re.search(r'\bms=(\d+)', text)
            if match: self.times.append(int(match.group(1)))
        if text.startswith('EVENT '): self.events.append(text)
        if text.startswith('HEALTH '): self.health.append(text)
        if text.startswith('UART_ERRORS '): self.uart_errors.append(text)
        if text.startswith('STAT '): self.stats.append(text)
        if text.startswith('TASK '): self.tasks.append(text)
        if text.startswith('HEAP '): self.heaps.append(text)
        if text == 'JOURNAL begin': self.dump_started += 1
        if text == 'JOURNAL end': self.dump_finished += 1

    def result(self, duration_ms, minimum_events, max_gap_ms=1500):
        gaps = [{'previous': a, 'next': b} for a, b in zip(self.times, self.times[1:]) if not 0 < b-a <= max_gap_ms]
        elapsed = self.times[-1]-self.times[0] if len(self.times) > 1 else 0
        errors = []
        if elapsed < duration_ms: errors.append('insufficient_mcu_interval')
        if gaps: errors.append('clock_discontinuity_or_missing_heartbeat')
        if len(self.boots) != 1: errors.append('expected_exactly_one_identified_boot')
        if self.expected_banner and self.boots != [self.expected_banner]: errors.append('running_firmware_banner_mismatch')
        if self.fatal: errors.append('fatal')
        if len(self.events) < minimum_events: errors.append('insufficient_events')
        if self.dump_started != self.dump_finished: errors.append('incomplete_dump')
        # A duration cannot exceed the entire observed uptime. In particular,
        # unsigned near-2^32 values exposed a backward 16-bit timer-wrap jump.
        timing_limit = ((max(self.times) if self.times else 0) + 1000) * 1000
        invalid_timing = [line for line in self.stats
                          if (match := re.search(r'\bmax_us=(\d+)', line)) and int(match[1]) > timing_limit]
        if invalid_timing: errors.append('impossible_internal_timing_duration')
        # Product failures are reported separately; they do not erase an executed experiment.
        counters = {}
        for line in self.health:
            for key, value in re.findall(r'(\w+)=(\d+)', line):
                counters[key] = max(counters.get(key, 0), int(value))
        uart_counters = {}
        for line in self.uart_errors:
            for key, value in re.findall(r'(\w+)=(\d+)', line):
                uart_counters[key] = max(uart_counters.get(key, 0), int(value))
        return dict(valid=not errors, validation_errors=errors, first_ms=self.times[0] if self.times else None,
                    last_ms=self.times[-1] if self.times else None, continuous_mcu_ms=elapsed,
                    heartbeat_count=len(self.times), event_count=len(self.events), boot_count=len(self.boots),
                    clock_gaps=gaps, fatal=self.fatal, counters_max=counters,
                    uart_error_counters=uart_counters,
                    dump_started=self.dump_started, dump_finished=self.dump_finished,
                    statistics=self.stats, tasks=self.tasks, heaps=self.heaps,
                    invalid_timing_statistics=invalid_timing)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('stand', type=Path)
    parser.add_argument('--scenario', type=Path, required=True)
    parser.add_argument('--port', type=int, required=True)
    parser.add_argument('--private-callback', type=Path)
    args = parser.parse_args()
    import serial
    stand = args.stand.resolve(); scenario = json.loads(args.scenario.read_text())
    raw, result_path = stand/'uart.raw', stand/('S2.result.json' if scenario['name'] == 'S2-hour' else 'result.json')
    if raw.exists() or result_path.exists(): raise SystemExit('refusing to overwrite an existing run')
    input_hashes = stand_input_hashes(stand)
    retained_scenario = stand/'scenario.input.json'
    if retained_scenario.exists() and retained_scenario.read_bytes() != args.scenario.read_bytes():
        raise SystemExit('retained scenario differs from requested input')
    if not retained_scenario.exists(): retained_scenario.write_bytes(args.scenario.read_bytes())
    expected = json.loads((stand/'identity.json').read_text())
    if digest(stand/'firmware.elf') != expected['elf_sha256']: raise SystemExit('ELF identity mismatch')
    image = (stand/'firmware.elf').read_bytes()
    banner_at = image.find(b'DrawerLog lab')
    if banner_at < 0: raise SystemExit('ELF has no identifiable boot banner')
    expected_banner = image[banner_at:image.index(b'\0', banner_at)].decode('ascii').strip()
    run_id = uuid.uuid4().hex
    evidence, sent, transport_errors = Evidence(expected_banner), [], []
    started = time.monotonic(); connection = None; buffer = b''; final_at = None
    state = {'pid': os.getpid(), 'run_id':run_id, 'state': 'waiting_for_single_connection', 'port': args.port,
             'elf_sha256': expected['elf_sha256'], 'scenario_sha256': digest(args.scenario),
             'scenario': scenario['name'], 'started_utc': datetime.datetime.now(datetime.timezone.utc).isoformat()}
    state['input_sha256'] = input_hashes
    atomic_json(stand/'collector-state.json', state)
    try:
        # Retry only before the first connection. A later disconnect invalidates continuity.
        while connection is None and time.monotonic()-started < 600:
            try: connection = serial.serial_for_url(f'rfc2217://127.0.0.1:{args.port}', baudrate=115200, timeout=0.5)
            except (serial.SerialException, OSError): time.sleep(0.1)
        if connection is None: raise RuntimeError('no RFC2217 connection within 600 seconds')
        state['state'] = 'collecting'; atomic_json(stand/'collector-state.json', state)
        pending = list(scenario.get('commands', [])); next_dump = scenario.get('dump_every_ms', 0)
        last_progress = time.monotonic()
        with raw.open('xb', buffering=0) as stream:
            while time.monotonic()-started < scenario.get('host_safety_seconds', 18000):
                data = connection.read(4096)
                if data:
                    stream.write(data); buffer += data; last_progress = time.monotonic()
                elif time.monotonic()-last_progress > 180:
                    raise RuntimeError('180 seconds without UART progress')
                while b'\n' in buffer:
                    line, buffer = buffer.split(b'\n', 1)
                    text = line.decode('ascii', errors='replace').strip(); evidence.line(text)
                    if not text.startswith('STATE ') or not evidence.times: continue
                    ms = evidence.times[-1]; first = evidence.times[0]
                    def send(value, reason):
                        connection.write(value.encode('ascii'))
                        sent.append({'observed_mcu_ms': ms, 'bytes': value, 'reason': reason})
                    while pending and ms >= pending[0]['at_ms']:
                        command = pending.pop(0); send(command['bytes'], 'scenario')
                    if next_dump and ms >= next_dump:
                        send('d', 'periodic_dump'); next_dump += scenario['dump_every_ms']
                    if ms-first >= scenario['duration_ms'] and final_at is None:
                        send(scenario.get('final_command', 'ds'), 'final_statistics'); final_at = ms
                        next_dump = 0
                    state.update(first_ms=first, last_ms=ms, events=len(evidence.events), state='collecting')
                    atomic_json(stand/'collector-state.json', state)
                    if final_at is not None and ms-final_at >= scenario.get('final_margin_ms', 5000): break
                if final_at is not None and evidence.times[-1]-final_at >= scenario.get('final_margin_ms', 5000): break
                if evidence.fatal: break
    except Exception as exc:
        transport_errors.append(type(exc).__name__ + ': ' + str(exc))
    finally:
        if connection: connection.close()
    result = evidence.result(scenario['duration_ms'], scenario.get('minimum_events', 0), scenario.get('max_gap_ms', 1500))
    if transport_errors:
        result['valid'] = False; result['validation_errors'].extend(transport_errors)
    result.update(state= 'validated' if result['valid'] else 'invalid', run_id=run_id, expected_banner=expected_banner, observed_banners=evidence.boots, elf_sha256=expected['elf_sha256'], collector_sha256=digest(Path(__file__)),
                  scenario_sha256=digest(args.scenario), commands=sent, raw_sha256=digest(raw) if raw.exists() else None,
                  timing='MCU STATE milliseconds; host times are watchdogs only; VCD audit pending',
                  vcd_audit='pending_native_Stop_and_export', finished_utc=datetime.datetime.now(datetime.timezone.utc).isoformat())
    atomic_json(result_path, result)
    state.update(state=result['state'], result=str(result_path)); atomic_json(stand/'collector-state.json', state)
    # One completion event. URL is private and is never logged.
    if args.private_callback:
        target = json.loads(args.private_callback.read_text())['targets'][0]
        payload = json.dumps({'event': 'collector_completed', 'eventId': str(stand)+':'+run_id, 'run_id':run_id, 'owner': target['owner'], 'result': str(result_path)}).encode()
        request = urllib.request.Request(target['url'], data=payload, headers={'Content-Type': 'application/json'}, method='POST')
        try:
            with urllib.request.urlopen(request, timeout=25) as response:
                atomic_json(stand/'completion-event.json', {'accepted': 200 <= response.status < 300, 'http_status': response.status})
        except Exception as exc: atomic_json(stand/'completion-event.json', {'accepted': False, 'error_type': type(exc).__name__})
    return 0 if result['valid'] else 1


if __name__ == '__main__': raise SystemExit(main())
