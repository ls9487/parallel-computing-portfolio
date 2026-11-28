"""Validate and summarize unprofiled A/B data. Python standard library only.
Usage: python analyze_ab_timing.py evidence\\ab_timing_controlled
Output: <evidence_dir>\\ab_comparison.csv
"""
import csv
import math
import statistics
import sys
from collections import defaultdict
from pathlib import Path


def fail(reason):
    raise SystemExit('ERROR: ' + reason)


def main():
    if len(sys.argv) != 2:
        fail('Usage: python analyze_ab_timing.py evidence\\ab_timing_controlled')
    directory = Path(sys.argv[1])
    if not directory.is_dir():
        fail(f'Not a directory: {directory}')
    sequence = [('one_1080_v3', '1080p', 'v3'),
                ('two_1080_v5', '1080p', 'v5'),
                ('three_1080_v5', '1080p', 'v5'),
                ('four_1080_v3', '1080p', 'v3'),
                ('one_4k_v5', '4K', 'v5'),
                ('two_4k_v3', '4K', 'v3'),
                ('three_4k_v3', '4K', 'v3'),
                ('four_4k_v5', '4K', 'v5')]
    rows = []
    for tag, resolution, variant in sequence:
        path = directory / (tag + '_raw.csv')
        log = directory / (tag + '_terminal.txt')
        if not path.is_file() or not log.is_file():
            fail(f'Missing evidence for {tag}')
        content = log.read_text(encoding='utf-8', errors='replace')
        pass_text = 'PASS: all RGB channels within +/-1.' if variant == 'v3' else 'PASS: correctness +/-1; coherent staged timing.'
        if pass_text not in content:
            fail(f'Correctness/measurement PASS missing: {tag}')
        with path.open(newline='', encoding='utf-8-sig') as handle:
            data = list(csv.DictReader(handle))
        if variant == 'v3':
            values = [float(item['elapsed_ms']) for item in data
                      if item['phase'] == 'gpu_pipeline_paired']
        else:
            values = [float(item['pipeline_ms']) for item in data]
        if len(values) != 15 or any(not math.isfinite(v) or v <= 0 for v in values):
            fail(f'Wrong count or invalid values in {tag}: {len(values)}')
        rows.append({'run': tag, 'resolution': resolution, 'protocol': variant,
                     'trials': len(values),
                     'mean_pipeline_ms': statistics.mean(values),
                     'median_pipeline_ms': statistics.median(values),
                     'stddev_pipeline_ms': statistics.pstdev(values),
                     'min_pipeline_ms': min(values),
                     'max_pipeline_ms': max(values)})
    dest = directory / 'ab_comparison.csv'
    with dest.open('w', newline='', encoding='utf-8') as handle:
        writer = csv.DictWriter(handle, fieldnames=list(rows[0]))
        writer.writeheader()
        writer.writerows(rows)
    print('8/8 runs verified; 120 GPU pipeline trials; correctness PASS.')
    for resolution in ('1080p', '4K'):
        a = [x for x in rows if x['resolution'] == resolution and x['protocol'] == 'v3']
        b = [x for x in rows if x['resolution'] == resolution and x['protocol'] == 'v5']
        av3 = statistics.mean(x['mean_pipeline_ms'] for x in a)
        av5 = statistics.mean(x['mean_pipeline_ms'] for x in b)
        print(f'{resolution}: v3 paired mean={av3:.4f} ms; v5 staged mean={av5:.4f} ms; v3/v5={av3/av5:.3f}x')
        print('  v3 means:', ', '.join(f'{x["mean_pipeline_ms"]:.4f}' for x in a))
        print('  v5 means:', ', '.join(f'{x["mean_pipeline_ms"]:.4f}' for x in b))
    print('Wrote', dest)
    print('WARNING: v3 includes separate CPU baseline work and v5 does not. The A/B results measure session-controlled differences, not their unique causal mechanism.')


if __name__ == '__main__':
    main()
