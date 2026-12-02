#!/usr/bin/env python3
"""Resource-aware OTA selector using historical benchmarks and live link probing.

Example:
 python ota_decision.py --csv ota_four_methods_results_.csv --probe-runs 10
 python ota_decision.py --csv ota_four_methods_results_.csv --no-probe
"""
import argparse
import csv
import json
import math
import statistics
import time
import urllib.request
from collections import defaultdict
from pathlib import Path

METHODS = ('FULL', 'COMPRESSED', 'BSDIFF', 'XDELTA')
FIELDS = ('elapsed_s', 'transfer_bytes', 'stm32_flash_program_bytes', 'stm32_peak_stack_bytes')

def number(row, key):
    try:
        value = float(row.get(key, ''))
        return value if math.isfinite(value) and value >= 0 else None
    except (ValueError, TypeError):
        return None

def probe(url, runs, timeout):
    payload = bytes(i % 256 for i in range(1024))
    durations, uart_times, retries = [], [], 0
    for i in range(runs):
        start = time.perf_counter()
        try:
            req = urllib.request.Request(url, payload, headers={'Content-Type':'application/octet-stream'}, method='POST')
            with urllib.request.urlopen(req, timeout=timeout) as response:
                result = json.load(response)
            duration = time.perf_counter() - start
            if result.get('status') != 'ok' or result.get('bytes') != len(payload):
                raise ValueError('invalid probe response')
            durations.append(duration)
            uart_times.append(float(result['uart_rtt_us']) / 1e6)
            retries += int(result.get('retries', 0))
            print(f'Probe {i+1}/{runs}: {duration*1000:.1f} ms, UART {uart_times[-1]*1000:.1f} ms')
        except Exception as exc:
            print(f'Probe {i+1}/{runs}: FAILED ({exc})')
    if not durations:
        return None
    return {'goodput': len(payload)/statistics.mean(durations), 'uart_s':statistics.mean(uart_times),
            'success_rate':len(durations)/runs, 'retries':retries, 'runs':runs}

def main():
    p = argparse.ArgumentParser(description='Resource-aware OTA method selector')
    p.add_argument('--csv', type=Path, default=Path('ota_four_methods_results_.csv'))
    p.add_argument('--old', default='OTA_Artifacts/firmware_red.bin')
    p.add_argument('--new', default='OTA_Artifacts/ota_prj.bin')
    p.add_argument('--probe-url', default='http://192.168.4.1/probe')
    p.add_argument('--probe-runs', type=int, default=10)
    p.add_argument('--probe-timeout', type=float, default=15)
    p.add_argument('--no-probe', action='store_true', help='Use historical elapsed times only')
    p.add_argument('--sim-goodput', type=float, default=None,
               help='Simulated effective throughput in bytes/s')
    p.add_argument('--reference-goodput', type=float, default=None,
                   help='Goodput in bytes/s during historical benchmarks; needed to subtract historical transfer time')
    p.add_argument('--max-stack', type=float, default=math.inf)
    p.add_argument('--max-transfer', type=float, default=math.inf)
    p.add_argument('--w-time', type=float, default=0.4)
    p.add_argument('--w-bytes', type=float, default=0.3)
    p.add_argument('--w-flash', type=float, default=0.2)
    p.add_argument('--w-stack', type=float, default=0.1)
    args = p.parse_args()
    if args.probe_runs < 1 or args.probe_timeout <= 0:
        p.error('Probe runs and timeout must be positive')
    if args.reference_goodput is not None and args.reference_goodput <= 0:
        p.error('--reference-goodput must be positive')
    weights = dict(zip(FIELDS, (args.w_time, args.w_bytes, args.w_flash, args.w_stack)))
    if any(w < 0 or not math.isfinite(w) for w in weights.values()) or sum(weights.values()) == 0:
        p.error('Weights must be finite, nonnegative and not all zero')
    with args.csv.open(newline='', encoding='utf-8-sig') as f:
        rows = list(csv.DictReader(f))
    groups = defaultdict(list)
    for row in rows:
        method = str(row.get('method','')).strip().upper()
        if method in METHODS:
            groups[method].append(row)
    summaries = {}
    for method in METHODS:
        actual = [r for r in groups[method] if str(r.get('success','')).lower() == 'true'
                  and 'ESTIMATED' not in str(r.get('measurement_note','')).upper()]
        if not actual:
            print(f'Skipping {method}: no completed measured run')
            continue
        # Only completed, non-estimated measurements are used for the decision.
        means = {}
        for field in FIELDS:
            vals = [number(r, field) for r in actual]
            vals = [v for v in vals if v is not None]
            if vals:
                means[field] = statistics.mean(vals)
        if len(means) == len(FIELDS):
            summaries[method] = (means, len(actual), len(groups[method]))
        else:
            print(f'Skipping {method}: missing measured fields')
    if not summaries:
        raise SystemExit('No methods with complete measured results in CSV')
    if args.sim_goodput is not None:
        if args.sim_goodput <= 0:
            p.error('--sim-goodput must be positive')
        link = {
            'goodput': args.sim_goodput,
            'success_rate': 1.0,
            'retries': 0,
        }
    else:
        link = None if args.no_probe else probe(
            args.probe_url, args.probe_runs, args.probe_timeout
        )
    if not args.no_probe and link is None:
        raise SystemExit('All probes failed; use --no-probe to select from historical results')
    if link:
        print(f"\nLive probe: {link['goodput']:.0f} B/s, {link['success_rate']*100:.0f}% success, {link['retries']} retries")
    # A measured historical elapsed time already includes communication time.
    # Only replace its transfer component if historical link goodput is known.
    # Otherwise use current transfer estimate as a conservative proxy, not a measured total.
    adjusted = {}
    for method, (values, measured, total) in summaries.items():
        vals = dict(values)
        if link:
            current_transfer = vals['transfer_bytes'] / link['goodput']
            if args.reference_goodput:
                old_transfer = vals['transfer_bytes'] / args.reference_goodput
                vals['elapsed_s'] = max(0.0, vals['elapsed_s'] - old_transfer) + current_transfer
            else:
                vals['elapsed_s'] = max(vals['elapsed_s'], current_transfer)
        adjusted[method] = (vals, measured, total)
    feasible = {m:v for m,v in adjusted.items() if v[0]['stm32_peak_stack_bytes'] <= args.max_stack
                and v[0]['transfer_bytes'] <= args.max_transfer}
    if not feasible:
        raise SystemExit('No feasible methods under these constraints')
    maxima = {field: max(item[0][field] for item in adjusted.values()) for field in FIELDS}
    scores = {m:sum(w*(v[0][f]/maxima[f] if maxima[f] else 0) for f,w in weights.items())/sum(weights.values())
              for m,v in feasible.items()}
    print('\nOTA DECISION RESULTS')
    print('METHOD        SCORE   TIME_EST(s)   BYTES   FLASH(B)   STACK(B)   MEASURED/TOTAL')
    for method in sorted(scores, key=scores.get):
        vals, measured, total = feasible[method]
        print(f'{method:12}  {scores[method]:.3f}   {vals["elapsed_s"]:10.2f}   {vals["transfer_bytes"]:7.0f}   '
              f'{vals["stm32_flash_program_bytes"]:8.0f}   {vals["stm32_peak_stack_bytes"]:8.0f}   {measured}/{total}')
    winner = min(scores, key=scores.get)
    print(f'\nSELECTED METHOD: {winner}')
    print(f'Run: python Benchmarking/ota_benchmark.py --old "{args.old}" --new "{args.new}" --method {winner} --runs 1 --send')
    if link and args.reference_goodput is None:
        print('NOTE: TIME_EST uses max(historical total, current stop-and-wait transfer proxy).')
        print('It is not a calibrated prediction of total OTA time.')
    print('NOTE: Reliability is not scored; probe success is link-wide, not method-specific.')

if __name__ == '__main__':
    main()
