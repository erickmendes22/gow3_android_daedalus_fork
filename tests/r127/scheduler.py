"""Extract both production scheduler loops. Run before compiling the integrated replay."""
import os, subprocess as sp, sys
from pathlib import Path
here=Path(__file__).resolve().parent
root=here.parents[1]
out=Path(sys.argv[1]).resolve()
os.chdir(out)
amd=Path('gpu/shadps4/video_core/amdgpu')
src=(out/'1'/amd/'liverpool.cpp').read_text()
header=(out/'1'/amd/'liverpool.h').read_text()
old=Path(os.environ['R127_QUEUE_OLD']).read_text() if 'R127_QUEUE_OLD' in os.environ else sp.check_output(
    ['git','-C',root,'show','e48e0dc34a224da6ec085700ce07d7f67e14babd:'+str(amd/'liverpool.cpp')],text=True)
assert src.count('ready_queues.Publish(')==2
for name in ['SubmitGfx','SubmitAsc']:
    block=src.split('void Liverpool::'+name+'(')[1].split('\n}')[0]
    assert block.index('queue_lock{queue.m_access}')<block.index('queue.submits.emplace')<block.index('++num_submits')<block.index('ready_queues.Publish')
for s,name in [(src,'new'),(old,'old')]:
    loop=s[s.index('        curr_qid = -1;'):s.index('        if (submit_done)')]
    Path(name+'loop.inc').write_text(loop)
Path('task.inc').write_text(header[header.index('    struct Task {'):header.index('    using CmdBuffer')])
sp.run(['g++','-std=c++20','-pthread','-O3','-I.', '-I',root/amd,here/'scheduler.cpp','-o','scheduler'],check=True)
sp.run(['./scheduler'],check=True,timeout=90)
