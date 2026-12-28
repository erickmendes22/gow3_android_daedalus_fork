"""Paired host metrics. Projected GPU starvation uses a fixed budget per synthetic frame."""
import statistics as st,sys,csv,random,math
from pathlib import Path
out=Path(sys.argv[1])
rows=list(csv.DictReader(open(out/'times.csv')))
budget={r['win']:int(r['gpu_us']) for r in csv.DictReader(open(sys.argv[2]))}
rng=random.Random(143)
def pct(a,p):
 return sorted(a)[math.ceil(len(a)*p)-1]
def median(x):return st.median(x)/1000
def interval(a):
 b=[median(rng.choices(a,k=len(a))) for _ in range(1000)]
 return pct(b,.025),pct(b,.975)
def model(r,f):
 active=budget[r['win']]
 t=active*f
 first=int(r['first_us']);last=int(r['last_us'])
 return max(0,first-t)+max(0,last-max(t,first)-active*(1-f))
def key(r):return (r['win'],r['profile'],r['rep'])
ref={key(r):r for r in rows if r['mode']=='0'}
with open(out/'summary.csv','w') as f:
 w=csv.writer(f)
 w.writerow('win scenario mode pairs total_ms saved_ms low high p99_ms first_ms gpucomm_ms drawrec_ms present_ms cpu_sum_ms model50_ms saved50_ms saved33_ms saved67_ms drains turns append pool_ms mean_saved_ms lent caught pairs_queued shared_ms'.split())
 for label in ['all',*budget]:
  for profile in ['62','63','64','65']:
   for m in range(9):
    a=[r for r in rows if r['profile']==profile and r['mode']==str(m) and (label=='all' or r['win']==label)]
    if not a:continue
    for r in a:
     assert (ref[key(r)]['writes'],ref[key(r)]['digest'],ref[key(r)]['peer_ns'])==(r['writes'],r['digest'],r['peer_ns'])
    def delta(k):return [k(ref[key(r)])-k(r) for r in a]
    def vals(k):return [int(r[k]) for r in a]
    dif=delta(lambda r:int(r['total_us']))
    cpu=['gpucomm_us','drawrec_us','present_us']
    numbers=[median(vals('total_us')),median(dif),*(interval(dif) if label=='all' else ['','']),pct(vals('total_us'),.99)/1000,median(vals('first_us')),*[median(vals(k)) for k in cpu],median([sum(int(r[k]) for k in cpu)for r in a]),median([model(r,.5) for r in a]),*[median(delta(lambda r:model(r,z)))for z in [.5,1/3,2/3]],*[st.median(vals(k)) for k in ['drains','turns','append']],median(vals('pool_us')),st.mean(dif)/1000,*[st.median(vals(k)) for k in ['lent','caught','pairs']],st.median(vals('peer_ns'))/1e6]
    w.writerow([label,profile,m,len(a),*[round(x,5) if x!='' else x for x in numbers]])
    if label=='all' and profile=='65' and m==8: assert median(dif)<-1
print('Validated',len(rows),'frames',len(ref),'paired groups')
