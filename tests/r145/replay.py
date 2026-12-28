"""Private input: R144 dados/. Real packet ring, fixed memory work, no delay injection."""
from pathlib import Path
import csv, re, subprocess as sp, tempfile,sys,statistics as st
here=Path(__file__).resolve().parent
base,new,data=map(Path,sys.argv[1:])
def rows(name): return list(csv.DictReader((data/(name+'.csv')).open()))
def selected(row): return int(row['janela'] or 0) in (*range(10,21),22,23)
pairs=rows('pares_estritos')
for group in ([p for p in pairs if int(p['r139_i'])==14],pairs):
 print('pairs',len(group),[st.mean(float(p[key]) for p in group) for key in ('economia_gap','economia_total')])
edges=[r for r in rows('correlacao_ticks') if selected(r) and r['ordem']=='2' and r['host_inicio_ms']]
for long in [False,True]:
 g=[r for r in edges if (float(r['queueMs'])>5)==long]
 print('second transition',len(g), 'median host/gap',*(st.median(float(r[key]) for r in g) for key in ('host_inicio_ms','queueMs')), 'prior known',sum(int(r['dest_known'])==int(r['from']) for r in g))
fences=[float(r['fenceUs'])/1000 for r in rows('fences_R144') if selected(r)]
print('fences',len(fences),sum(fences),max(fences),sum(v>=10 for v in fences))
blocks=(data/'logs/android-game.log').read_text(errors='replace').split('Frame stats: ')
jobs=[]
for p in pairs:
 i=int(p['r144_i']); b=blocks[i]; fps=float(b.split()[0])
 assert ' 0 shader/pipeline compiles' in b
 def rate(key): return round(int(re.search(key+r'=(\d+) \(',b)[1])/fps)
 d=int(float(p['r144_draws']))
 # Match the recorded single-tail incidence, not the faster host consumer's lead.
 ext=int(re.search(r'GOW144 single=\d+ extended=(\d+)',b)[1])
 frames=int(re.findall(r'copy wait frames=(\d+)',blocks[i-1])[-1])
 jobs.append((d,rate('WaitRegMem'),rate('ReleaseMem'),int(float(p['r144_copyBytes']))//d,round(ext/frames)))
print('draws/reg/rel/bytes per draw/extensions',list(map(st.mean,zip(*jobs))))
v=Path('candidate/gpu/shadps4/video_core')
host=(here.parent/'r138/pipe.cpp').read_text().split('#include "baseline.inc"')[0].replace('#include "scheduler.h"','')
def pipe(folder):
 s=(folder/v/'renderer_vulkan/vk_draw_pipe.h').read_text()
 return s[s.index('namespace Vulkan {'):].replace('if (tail144 && budget_us', 'if (extended144 < limit145 && tail144 && budget_us')
a,b=pipe(base),pipe(new)
def splice(x,y):
 start='        if (sleeping.load('
 end='            wake.fetch_add'
 return x[:x.index(start)]+y[y.index(start):y.index(end)]+x[x.index(end):]
src=host+"\nstatic thread_local u64 limit145;\n"
for i,s in enumerate((a,splice(a,b),splice(b,a),b)):
 src+=s.replace('namespace Vulkan {',f'namespace V{i} {{')
src+=(here/'ring.cpp').read_text()
with tempfile.TemporaryDirectory() as tmp:
 f=Path(tmp)/'main.cpp';f.write_text(src)
 exe=f.with_suffix('')
 sp.run(['g++','-O2','-std=c++20','-pthread','-I',new/v/'amdgpu',f,'-o',exe],check=True)
 out=sp.check_output([exe],input=''.join('%d %d %d %d %d\n'%j for j in jobs),text=True,timeout=75)
 vals=[list(map(float,l.split())) for l in out.splitlines()]
 print('mode wall producerCPU consumerCPU drain ready p99 long>33ms extended work')
 for i in range(4):
  g=[r[1:] for r in vals if r[0]==i]
  t=sorted(r[0] for r in g)
  print(i,*[round(st.median(c),4) for c in zip(*g[:])][:5],round(t[int(len(t)*.99)],4),sum(x>33.333 for x in t),sum(r[5] for r in g),sum(r[6] for r in g))
