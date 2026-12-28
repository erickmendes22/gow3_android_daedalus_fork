"""Prepare applied source layers for native host checks. No Android build."""
from pathlib import Path
import sys,shutil,subprocess as sp
root=Path(__file__).resolve().parents[2]
out=Path(sys.argv[1]).resolve()
out.mkdir(parents=True)
v=Path('gpu/shadps4/video_core')
source=out/'candidate'
shutil.copytree(root/'gpu/shadps4',source/'gpu/shadps4')
shutil.copytree(root/'gpu/shim',source/'gpu/shim')
for rev in 'parallel r54 r55 r56 r57 r59 r60 r61 r68 r82 r83 r84 r86 r92 r93 r122 r130 r137 r138 r140 r141 r142 r143 r144 r145 r146'.split():
    if rev=='r146' and sys.argv[2:] == ['--r145']: break
    if rev=='r145' and sys.argv[2:] == ['--r144']: break
    if rev=='r140':
        if sys.argv[2:] == ["--r139"]:
            break
        for rel in ('amdgpu/liverpool.cpp','amdgpu/gow138_wait.h','renderer_vulkan/vk_draw_pipe.h'):
            f=out/'r139'/v/rel
            f.parent.mkdir(parents=True,exist_ok=True)
            shutil.copyfile(source/v/rel,f)
    if rev=='r138':
        for rel in ('amdgpu/liverpool.cpp','renderer_vulkan/vk_draw_pipe.h','renderer_vulkan/gow59_push.h'):
            f=out/'baseline'/v/rel
            f.parent.mkdir(parents=True,exist_ok=True)
            shutil.copyfile(source/v/rel,f)
    patch=root/'tools/android/bionic'/f'gow2018-{rev}.patch'
    sp.run(['git','apply',*(['--recount'] if rev=='parallel' else []),patch],check=True,cwd=source)
sp.run(['git','apply','-R','--check',patch],check=True,cwd=source)
