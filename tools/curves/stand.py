"""Repeat just the stand view with shuffled method order. Run inside tall/."""
import csv
from pathlib import Path
import random
from statistics import median
import subprocess
import sys


def run_stand(folder, width, writer):
    cases = {(0, 6), (1, 8), (2, 3), (3, 3), (4, 6)}
    subset = []
    for line in (Path(folder) / 'prairie.txt').read_text().splitlines():
        fields = line.split()
        key = tuple(map(int, fields[:2]))
        if 'prairie-stand' in fields[-1] and key in cases:
            subset.append(fields[:-1] + ['-'])
    assert len(subset) == len(cases)
    gen = random.Random(134)
    lines = []
    for _ in range(7):
        gen.shuffle(subset)
        lines.extend(' '.join(row)+'\n' for row in subset)
    result = subprocess.run(['./bench', 'prairie.bin', str(width), str(width*9//16)],
                            input=''.join(lines), text=True, stdout=subprocess.PIPE, check=True)
    rows = list(csv.DictReader(result.stdout.splitlines()))
    for mode, count in sorted(cases):
        times = [float(row['shadow_ms']) + float(row['view_ms']) for row in rows
                 if int(row['mode']) == mode and int(row['n']) == count and row['trial'] != '-1']
        assert len(times) == 63
        rounds = [median(times[i:i+9]) for i in range(0, len(times), 9)]
        writer.writerow([width, mode, count, *(round(v, 4) for v in rounds), round(median(times), 4)])


if __name__ == '__main__':
    out = csv.writer(sys.stdout, lineterminator='\n')
    out.writerow(['width', 'mode', 'n', *(f'round_{i}_ms' for i in range(1,8)), 'p50_ms'])
    run_stand('small', 960, out)
    run_stand('full', 1920, out)
