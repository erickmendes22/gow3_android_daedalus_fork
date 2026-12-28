"""Summarize a completed replay. Never select samples by elapsed time."""
import csv
import math
import statistics as stats
import sys
from pathlib import Path


def read(path):
    with path.open() as f:
        return [list(map(float, row)) for row in csv.reader(f)]


def p99(xs):
    values = sorted(xs)
    pos = (len(values)-1)*.99
    frac = pos-math.floor(pos)
    return values[math.floor(pos)]*(1-frac) + values[math.ceil(pos)]*frac


variants = '110 114 117 120 fault upload mrt both full'.split()
data = {v: read(Path(sys.argv[1])/(v+'.csv')) for v in variants}
base = data['117']
for rows in data.values():
    assert len(rows) == len(base) and len(rows) % 335 == 0
    assert all(a[:3] == b[:3] and a[-1] == b[-1] for a,b in zip(base, rows))
for label, choose in [
    ('all', lambda r: True),
    ('12MiB', lambda r: r[2] == 12*2**20),
    ('12MiB_gc_burst', lambda r: r[2] == 12*2**20 and r[3] >= 12),
    ('12MiB_idle_gc', lambda r: r[2] == 12*2**20 and r[3] == 0),
    ('large', lambda r: r[2] > 16*2**20),
]:
    ids = [i for i,r in enumerate(base) if choose(r)]
    print(label,len(ids),'us per batch')
    print('policy evict99 cpu50 cpu99 writer_mean writer99 wait_mean wait99 total50 total99')
    for v, rows in data.items():
        columns = list(zip(*(rows[i] for i in ids)))
        print(v, *(round(fn(columns[k]), 2) for k,fn in [
            (3,p99),(13,stats.median),(13,p99),(7,stats.mean),(7,p99),
            (9,stats.mean),(9,p99),(10,stats.median),(10,p99)]))
