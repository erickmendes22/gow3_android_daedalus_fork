"""Paired coordinator CPU and elapsed times. Time columns in milliseconds."""
import csv,sys,statistics
from pathlib import Path
from collections import defaultdict
med=statistics.median
path=Path(sys.argv[1])
data=defaultdict(dict)
for row in csv.reader((path/'times.csv').open()):
    log,window,rep,scenario,mode,count,draws=map(int,row[:7])
    k=(log,window,rep,scenario,count,draws)
    assert mode not in data[k]
    data[k][mode]=tuple(map(float,row[7:]))
assert data and all(sorted(r)==[0,1,2,3,4,7] for r in data.values())
def p99(t):return sorted(t)[(99*len(t)-1)//100]
def show(label,rows,m):
    if not rows:return
    a,b=[[r[mode] for r in rows] for mode in (0,m)]
    print(label,m,len(rows),*[round(x,4) for x in
        (med(i[0] for i in a),med(i[0] for i in b),med(i[0]-j[0] for i,j in zip(a,b)),
         med(i[1]-j[1] for i,j in zip(a,b)),p99([i[1] for i in a]),p99([i[1] for i in b]))])
for scenario in sorted({k[3] for k in data}):
    print('scenario',scenario,'mode n cpu_ref cpu_new saved_cpu saved_elapsed elapsed_p99_ref elapsed_p99_new')
    for group in ['medium','heavy','mixed']:
        pairs=[(k,r) for k,r in data.items() if k[3]==scenario and
               ('mixed' if k[4] else 'heavy' if k[5]>=2500 else 'medium')==group]
        for m in [1,2,3,4,7]:show(group,[r for k,r in pairs],m)
        if group!='medium':
            for log in sorted({k[0] for k,r in pairs}):
                show(group+'-'+str(log),[r for k,r in pairs if k[0]==log],7)
if (path/'ring.csv').exists():
    d={(int(i),int(m)):list(map(int,r)) for i,m,*r in csv.reader((path/'ring.csv').open())}
    for m in [0,2]:
        print('ring excess bytes/packet',64*m,'saved CPU ns, elapsed ns, ring bytes',
              *[med(d[i,m][j]-d[i,m+1][j] for i in range(64)) for j in range(3)])
for scenario in sorted({k[3] for k in data}):
    heavy=[r for k,r in data.items() if k[3]==scenario and not k[4] and k[5]>=2500]
    if not heavy:continue
    for a,b in [(1,3),(3,7)]:
        print('heavy scenario',scenario,'modes',a,b,'paired savings CPU elapsed ms',
              *[round(med(r[a][j]-r[b][j] for r in heavy),4) for j in (0,1)])
