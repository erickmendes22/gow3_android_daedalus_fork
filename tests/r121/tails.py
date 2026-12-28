"""Summarize host batches by volume. No filtering by latency or cross-mode pairing."""
import csv
from collections import defaultdict
from pathlib import Path
import statistics
import sys

def quantile(values, q):
    pos = (len(values) - 1) * q
    lo = int(pos)
    return values[lo] + (pos - lo) * (values[min(lo + 1, len(values)-1)] - values[lo])

def report(folder):
    print('variant,MiB,n,metric,median_ms,mean_ms,p95_ms,p99_ms,max_ms')
    metrics = {5:'prepare',6:'draw',7:'writer',8:'copy_wait',9:'wait',10:'submit',13:'cpu'}
    phases = dict(enumerate(('enqueue','gc','queries','protect','mrt','record_wait'),17))
    for path in sorted(folder.glob('*.csv')):
        groups = defaultdict(list)
        with path.open() as f:
            for row in csv.reader(f):
                if len(row) not in (16,17,23):
                    raise ValueError(f'{path}: unsupported column count')
                r = list(map(float,row))
                if len(r)==23 and abs(sum(r[17:])+r[8]-r[10]) > .005:
                    raise ValueError(f'{path}: phase sum differs from submit time')
                variant = 'cross'+str(int(r[16])) if path.stem=='cross' else path.stem
                groups[variant,int(r[2])//(1<<20)].append(r)
        for (variant,size), rows in sorted(groups.items()):
            for i,name in (metrics | (phases if len(rows[0])==23 else {})).items():
                values = sorted(r[i]/1000 for r in rows)
                results = (statistics.median(values),statistics.mean(values),
                           quantile(values,.95),quantile(values,.99),values[-1])
                print(variant,size,len(rows),name,*(f'{x:.6f}' for x in results),sep=',')

if __name__ == '__main__':
    report(Path(sys.argv[1]))
