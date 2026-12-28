"""Print per-size timing summaries of completed heavy.py runs."""
import csv
from pathlib import Path
import statistics as st
import sys

cases = {}
for name in sorted(Path(sys.argv[1]).glob('[0-7].csv')):
    with name.open() as stream:
        cases[name.stem] = [list(map(float, row)) for row in csv.reader(stream)]
base = cases['0']
assert base and len(base) % 335 == 0
for key, rows in cases.items():
    assert len(rows)==len(base)
    assert all(x[:5]==y[:5] and x[11]==y[11] for x,y in zip(rows,base))
    assert all(x[14]==int(key) and x[16]==int(key) for x in rows)
print('MiB case count CPU50 writerMean waitMean total50 total99 (us)')
for size in [0,12,39,79]:
    for key, rows in cases.items():
        subset=[x for x in rows if not size or x[2]==size*2**20]
        cols=list(zip(*subset))
        print(size or 'all',key,len(subset),*[round(n,2) for n in (
            st.median(cols[13]), st.mean(cols[7]),st.mean(cols[9]),
            st.median(cols[10]),st.quantiles(cols[10],n=100,method='inclusive')[98])])
