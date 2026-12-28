"""Private host replay. Pass two applied layers, calibration csv and output directory."""
from pathlib import Path
import csv,subprocess as sp,sys
here=Path(__file__).resolve().parent
out=Path(sys.argv[4]).resolve()
out.mkdir(parents=True,exist_ok=True)
sources=[Path(r).resolve()/'candidate/gpu/shadps4/video_core' for r in sys.argv[1:3]]
v=sources[-1]
def between(s,a,b):
 i=s.index(a);return s[i:s.index(b,i)]
for rev,root in zip([139,144],sources):
 amd=root/'amdgpu'
 code=(amd/'liverpool.cpp').read_text()
 compute=code[code.index('Liverpool::Task Liverpool::ProcessCompute('):]
 wait=between(compute,'        case PM4ItOpcode::WaitRegMem: {','        case PM4ItOpcode::ReleaseMem:')
 (out/f'wait{rev}.inc').write_text(wait)
 gate=between(compute,'                while (!pending_fences.empty()','\n            }\n        }\n        if (busy && !queued_label)')
 (out/f'gate{rev}.inc').write_text(gate)
 present=(root/'renderer_vulkan/vk_presenter.cpp').read_text().split('void Presenter::Present(Frame*')[1]
 pub=between(present,'    const auto free_frame =','    // A skipped blit')
 if rev==139:
  body=between(present.split('    scheduler.Flush(info);')[-1],'    // Present to swapchain.','    if (!is_reusing_frame && is_game_frame)')
  assert 'submit_lock' in body and 'free_frame();' in body
 else:
  body=present.split('    scheduler.Flush(info);')[-1].split('#ifdef __ANDROID__')[1].split('#else')[0]
  assert body.count('free_frame();')==2 and 'frame->' not in body
 assert 'device.waitForFences(frame->present_done' in present and 'info.AddSignal(frame->present_done)' in present
 (out/f'present{rev}.inc').write_text(pub+body)
 loop=between(code,'        curr_qid = -1;','        if (submit_done)')
 if rev==139: old=loop

(out/'newloop.inc').write_text(loop)
(out/'oldloop.inc').write_text(old)
(out/'task.inc').write_text(between((amd/'liverpool.h').read_text(),'    struct Task {','    using CmdBuffer'))
(out/'scheduler.h').write_text((here.parent/'r127/scheduler.h').read_text().replace('struct Schedule {','''#include "gow138_wait.h"
struct Schedule {
    AmdGpu::Poll138 poll138;
    bool backoff138=true;
    std::stop_token stoken;
    void CompleteSubmit134(){assert(num_submits.fetch_sub(1)>0);}''').replace('if(current)ready_queues.Publish(id);','ready_queues.Publish(id);').replace('else num_mapped_queues','if(!current)num_mapped_queues'))
pipe=(v/'renderer_vulkan/vk_draw_pipe.h').read_text()
previous=(sources[0]/'renderer_vulkan/vk_draw_pipe.h').read_text()
(out/'base.inc').write_text(previous[previous.index('namespace Vulkan {'):].replace('namespace Vulkan','namespace Previous'))
a=(sources[0]/'amdgpu/gow138_wait.h').read_text()
b=(amd/'gow138_wait.h').read_text()
assert between(a,'bool Batch138(','\n}')==between(b,'bool Batch138(','\n}')
(out/'candidate.inc').write_text(pipe[pipe.index('namespace Vulkan {'):])
(out/'host.h').write_text((here.parent/'r138/pipe.cpp').read_text().split('#include "baseline.inc"')[0])
sp.run(['g++','-std=c++20','-pthread','-O3','-I',out,'-I',amd,'-I',v,here/'compare.cpp','-o',out/'flow'],check=True)
rows=list(csv.DictReader(open(sys.argv[3])))
assert rows
with open(out/'times.csv','w') as f:
 sp.run([out/'flow'],input=''.join(' '.join(r.values())+'\n' for r in rows),text=True,stdout=f,check=True,timeout=165)
sp.run([sys.executable,here/'report.py',out,sys.argv[3]],check=True)
