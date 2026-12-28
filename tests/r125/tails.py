"""Pair runs by seed and frame, optionally pooling independent replay directories."""
import csv
from pathlib import Path
from statistics import median
import sys

def load(mode):
    data={}
    for arg in sys.argv[1:]:
        with open(Path(arg)/f'{mode}.csv') as f:
            for row in csv.reader(f):
                key=tuple(row[:2])
                assert key not in data and int(row[14])==mode
                data[key]=row
    return data

def p99(values):
    return sorted(values)[(99*len(values)-1)//100]

base=load(7)
assert base
for mode in (15,23,39,63):
    test=load(mode)
    assert base.keys()==test.keys()
    assert all(r[:5]+r[11:12]==test[k][:5]+test[k][11:12] for k,r in base.items())
    for size in (0,12,39,79):
        keys=[k for k in base if not size or int(base[k][2])==size*1024**2]
        if not keys: continue
        for col in ([13,10,7,9] if mode==63 else [13]):
            a=[float(base[k][col]) for k in keys]
            b=[float(test[k][col]) for k in keys]
            gains=[x-y for x,y in zip(a,b)]
            print(mode,size,col,len(a),*(round(x/1000,4) for x in
                  [median(a),median(b),median(gains),p99(a),p99(b)]))
