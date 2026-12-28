import csv,sys,statistics as st
from collections import defaultdict
from pathlib import Path
data=defaultdict(dict)
for r in csv.reader(open(Path(sys.argv[1])/'times.csv')):
    log,w,d,skew,rep,mode,c=map(int,r[:7])
    k=log,w,d,skew,rep,c,float(r[7])
    assert mode not in data[k]
    data[k][mode]=tuple(map(float,r[8:]))
assert data and all(sorted(r)==[0,1,2,3,4,7,15,18,31] for r in data.values())
print('log window draws skew compiles compile_ms mode n cpu_saved_ms elapsed_saved_ms markers poll_ns poll_parks')
for tags in sorted({k[:4]+k[5:] for k in data}):
    a=[v for k,v in data.items() if k[:4]+k[5:]==tags]
    for i in (1,2,3,4,7,15,18,31):
        print(*tags,i,len(a),*[round(st.median(r[0][j]-r[i][j] for r in a),4) for j in (0,1)],*[st.median(r[i][j] for r in a) for j in (2,3,4)])
