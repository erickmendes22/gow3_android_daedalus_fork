"""Run after tests/r126/replay.py, passing its directory and repetition count."""
import os, subprocess as sp, sys
from pathlib import Path
here=Path(__file__).resolve().parent
root=here.parents[1]
out=Path(sys.argv[1]).resolve()
os.chdir(out)
vk=Path('gpu/shadps4/video_core/renderer_vulkan')
src=(out/'1'/vk/'vk_rasterizer.cpp').read_text()
assert 'TrackWrite127(address, size, draw_pipe->Head() + 1)' in src
assert 'RebaseWrites127(before127, draw_pipe->Head())' in src
assert 'if (!is_indirect && rasterizer->CanReadCommands(addr, bytes))' in (out/'1'/vk.parent/'amdgpu/liverpool.cpp').read_text()
runner=(root/'tools/android/bionic/run-bionic.sh').read_text()
body=runner[runner.index('export GOW2018_CONST1K='):runner.index('export GOW2018_INLINE_CONSTANTS=1')]
for action,off,value in [('game',0,1),('game',1,0),('precompile',0,0),('vulkan',0,0)]:
    sp.run(['sh','-ec',f'action={action}; GOW2018_BALANCED=0; GOW127_NO_IB={off}\n'+body+f'test "$GOW2018_IB" = {value}'],check=True)
old=Path(os.environ['R127_OLD']).read_text() if 'R127_OLD' in os.environ else sp.check_output(
    ['git','-C',root,'show','e48e0dc34a224da6ec085700ce07d7f67e14babd:'+str(vk/'vk_rasterizer.cpp')],text=True)
for s,name in [(src,'current'),(old,'prior')]:
    core=s[s.index('void Rasterizer::NotePendingGpuWrite'):s.index('void Rasterizer::CollectRingBindings')]
    Path(name+'.inc').write_text(core.replace('Rasterizer::',''))
sp.run(['g++','-O3','-pthread','-std=c++20','-I.', '-I',root/vk.parent/'amdgpu','-I',here.parent/'r125','-I',root/'gpu/shadps4','-I',root/'gpu/shim',here/'queue.cpp','-o','queue-test'],check=True)
with open('queue.csv','w') as f:
    sp.run(['./queue-test',sys.argv[2]],stdin=open('inputs'),stdout=f,check=True)
