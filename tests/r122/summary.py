"""Summarize the weighted replay without mixing workload, volume or cache state."""
import csv,statistics as s,sys
from collections import defaultdict
d=defaultdict(list)
with open(sys.argv[1]) as f:
    for source,run,v,frame,n,slots,rep,ns in csv.reader(f):
        d[source,int(frame),int(n),int(slots),int(v),'warm' if int(rep) else 'cold'].append(int(ns)/1e6)
print('capture,frame,queries,regions,rev,state,n,median_ms,mean_ms,p95_ms,p99_ms,max_ms')
for key,t in sorted(d.items()):
    q=s.quantiles(t,n=100,method='inclusive')
    print(*key,len(t),*(round(x,6) for x in (s.median(t),s.mean(t),q[94],q[98],max(t))),sep=',')
