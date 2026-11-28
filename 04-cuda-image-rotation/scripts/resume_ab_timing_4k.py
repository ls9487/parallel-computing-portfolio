"""safe 4K-only resume for Windows (Python standard library).

Run in the VS 2022 Developer Command Prompt from the applied#2 project directory:
    python resume_ab_timing_4k.py

Requirements: original evidence/ab_timing_controlled and both A/B compiled executables.
Checks SHA-256 against the FIRST run's recorded source/executable hashes.
Does not overwrite existing trial CSVs or terminal logs; 1080p evidence remains intact.
"""
from __future__ import annotations

import csv
import hashlib
import re
import subprocess
import sys
from pathlib import Path

BASE = Path(__file__).resolve().parent
OUT = BASE / 'evidence' / 'ab_timing_controlled'

EARLIER = [
    ('one_1080_v3', 'v3'),
    ('two_1080_v5', 'v5'),
    ('three_1080_v5', 'v5'),
    ('four_1080_v3', 'v3'),
]
PENDING = [
    ('one_4k_v5', 'v5'),
    ('two_4k_v3', 'v3'),
    ('three_4k_v3', 'v3'),
    ('four_4k_v5', 'v5'),
]
PASS_TEXT = {
    'v3': 'PASS: all RGB channels within +/-1.',
    'v5': 'PASS: correctness +/-1; coherent staged timing.',
}


def abort(message: str) -> None:
    raise SystemExit('ERROR: ' + message)


def sha256(path: Path) -> str:
    d = hashlib.sha256()
    with path.open('rb') as stream:
        for data in iter(lambda: stream.read(1024 * 1024), b''):
            d.update(data)
    return d.hexdigest().lower()


def check_recorded_hash(file_name: str, hash_name: str) -> None:
    filepath = BASE / file_name
    hashfile = OUT / hash_name
    if not filepath.is_file() or not hashfile.is_file():
        abort(f'Missing {file_name} or recorded hash file {hash_name}; will not proceed.')
    saved = hashfile.read_text(encoding='utf-8', errors='replace')
    found = re.findall(r'(?im)^\s*([0-9a-f]{64})\s*$', saved)
    if len(found) != 1:
        abort(f'Cannot unambiguously parse SHA256 from {hash_name}; preserve evidence.')
    actual = sha256(filepath)
    if actual != found[0].lower():
        abort(f'{file_name} differs from first run: {actual} vs {found[0]}. '
              'Do not mix source/executables across sessions.')
    print(f'SHA256 PASS: {file_name}')


def verify_run(name: str, variant: str) -> None:
    raw = OUT / f'{name}_raw.csv'
    summary = OUT / f'{name}_summary.csv'
    log = OUT / f'{name}_terminal.txt'
    for p in (raw, summary, log):
        if not p.is_file() or p.stat().st_size == 0:
            abort(f'Missing/empty evidence: {p}')
    if PASS_TEXT[variant] not in log.read_text(encoding='utf-8', errors='replace'):
        abort(f'Missing correctness PASS in {log}')
    with raw.open('r', encoding='utf-8-sig', newline='') as handle:
        rows = list(csv.DictReader(handle))
    if variant == 'v3':
        measures = [r for r in rows if r.get('phase') == 'gpu_pipeline_paired']
    else:
        measures = [r for r in rows if r.get('pipeline_ms') not in ('', None)]
    if len(measures) != 15:
        abort(f'{name}: expected 15 pipeline trials, found {len(measures)}')


def main() -> None:
    if not OUT.is_dir() or not (OUT / 'PROTOCOL.txt').is_file():
        abort('Existing evidence\\ab_timing_controlled folder or PROTOCOL.txt is missing.')
    for name, variant in EARLIER:
        verify_run(name, variant)
    print('Existing 1080p evidence: 4/4 PASS, no rerun required.')

    for name, variant in PENDING:
        for suffix in ('_raw.csv', '_summary.csv', '_terminal.txt'):
            file = OUT / (name + suffix)
            if file.exists():
                abort(f'4K evidence already exists: {file}. Refusing to overwrite; inspect it first.')

    for file, reference in [
        ('image_rotation_paired_v3.cu', 'source_v3_sha256.txt'),
        ('image_rotation_transfer_probe_v5.cu', 'source_v5_sha256.txt'),
        ('ab_paired_v3.exe', 'exe_v3_sha256.txt'),
        ('ab_transfer_v5.exe', 'exe_v5_sha256.txt'),
    ]:
        check_recorded_hash(file, reference)

    with (OUT / 'ab_resume_4k_protocol.txt').open('w', encoding='utf-8') as p:
        p.write('safe resume, 4K only. Original 1080p data retained.\n'
                'Same executables and source SHA-256 as initial run.\n'
                '3840x2160, angle=37, CUDA block=16x16, warmups=40, trials=15.\n'
                'Order: v5, v3, v3, v5. Measurements not a causal isolation.\n')

    gpu_info = OUT / 'gpu_after_resume.txt'
    with gpu_info.open('w', encoding='utf-8') as output:
        # Optional system note only; failure does not invalidate the image-rotation result.
        try:
            subprocess.run(['nvidia-smi'], cwd=BASE, stdout=output,
                           stderr=subprocess.STDOUT, check=False)
        except FileNotFoundError:
            output.write('nvidia-smi unavailable\n')

    for name, variant in PENDING:
        exe = BASE / ('ab_paired_v3.exe' if variant == 'v3' else 'ab_transfer_v5.exe')
        command = [str(exe), '--width', '3840', '--height', '2160', '--angle', '37',
                   '--block-x', '16', '--block-y', '16', '--warmup', '40',
                   '--repeats', '15', '--csv', str(OUT / f'{name}_summary.csv'),
                   '--raw-csv', str(OUT / f'{name}_raw.csv'),
                   '--out', str(OUT / 'scratch_4k.bmp')]
        print(f'Running {name} ...', flush=True)
        log = OUT / f'{name}_terminal.txt'
        with log.open('w', encoding='utf-8') as output:
            result = subprocess.run(command, cwd=BASE, stdout=output,
                                    stderr=subprocess.STDOUT, check=False)
        if result.returncode != 0:
            abort(f'{name} exit code {result.returncode}; inspect {log}. '
                  'Preserve all evidence; do not automatically rerun.')
        verify_run(name, variant)
        print(f'PASS: {name}', flush=True)

    checker = BASE / 'analyze_ab_timing.py'
    if not checker.is_file():
        abort('Eight experiment runs finished; analyze_ab_timing.py is missing. '
              'Copy the original analyzer into the project and run it manually.')
    analysis = subprocess.run([sys.executable, str(checker), str(OUT)], cwd=BASE,
                              check=False)
    if analysis.returncode != 0:
        abort('Eight runs finished, but the analyzer reported an error. Preserve evidence.')
    (OUT / 'COMPLETE.txt').write_text('A/B: all eight runs completed and analyzed; '
                                      '4K resumed safely with matching source/EXE hashes.\n',
                                      encoding='utf-8')
    print('DONE: 8/8 runs; original four 1080p runs were retained; 4K 4/4 PASS.')
    print('Please ZIP evidence\\ab_timing_controlled and upload it.')


if __name__ == '__main__':
    main()
