"""Compare elapsed and producer CPU deltas in ms. Never pool mixed compilation windows."""
import csv,sys
from collections import defaultdict
from statistics import median
from pathlib import Path
data=defaultdict(dict)
for row in csv.reader((Path(sys.argv[1])/'queue.csv').open()):
    log,w,rep,conflict,m,c,d,slots,ib,skip=map(int,row[:10])
    key=(log,w,rep,conflict,'mixed' if c else 'heavy' if d>=2500 else 'medium',slots)
    assert m not in data[key] and skip<=ib and (not skip or m in (3,7) and conflict<100)
    data[key][m]=(*map(float,row[10:]),ib,skip)
assert data and all(sorted(r)==[0,1,3,4,7] for r in data.values())
def p99(v):return sorted(v)[(len(v)*99-1)//100]
print('group conflicts slots n indexed_cpu ib_cpu scheduler_cpu total_cpu elapsed p99_old p99_new skipped_fraction')
for name in ['medium','heavy','mixed']:
    for conflict in [0,50,100]:
        for slots in [0,16,128,512]:
            rows=[r for k,r in data.items() if k[3]==conflict and k[4]==name and (not slots or k[5]==slots)]
            if not rows:continue
            def delta(x,y,i):return median(r[x][i]-r[y][i] for r in rows)
            print(name,conflict,slots,len(rows),*[round(x,5) for x in (
                delta(0,1,0),delta(1,3,0),delta(0,4,0),delta(0,7,0),delta(0,7,1),
                p99([r[0][1] for r in rows]),p99([r[7][1] for r in rows]),
                sum(r[7][3] for r in rows)/max(1,sum(r[7][2] for r in rows)))])
