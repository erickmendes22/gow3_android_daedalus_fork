"""Compare renderer snippets without a game build. Arguments: draw count and layout run length."""
from pathlib import Path
import os,subprocess as sp,tempfile,sys
root=Path(__file__).resolve().parents[2]
vk='gpu/shadps4/video_core/renderer_vulkan/'
base='2c810937c2b8306502ce279ed86a04301540134f'
def read(name,old):
    if old and not os.getenv('R124_BASE'):
        return sp.check_output(['git','-C',root,'show',base+':'+name],text=True)
    return ((Path(os.environ['R124_BASE']) if old else root)/name).read_text()
def code(old):
    patch=read('tools/android/bionic/gow2018-r61.patch',old)
    desc=patch.split('+++ b/'+vk+'gow61_desc.h\n')[1].splitlines()[1:]
    push=patch[patch.index('+    struct Delta'):patch.index('     bool repeated(')]
    body='template<class Layout> struct Push59 {Layout last{};size_t size{};unsigned char bytes[256]{};void clear(){size=0;}\n'
    body+='\n'.join(line[1:] for line in push.splitlines())+'\n};'
    s=read(vk+'vk_barrier_tracker.h',old)+''.join(l+'\n' for l in read(vk+'vk_barrier_tracker.cpp',old).splitlines() if not l.startswith('#include'))
    s+='\n'+'\n'.join(l[1:] for l in desc)+'\nnamespace Vulkan {\n'+body+'\n}\n'
    return s.replace('namespace Vulkan','namespace Before') if old else s
if __name__=="__main__":
    with tempfile.TemporaryDirectory() as t:
        d=Path(t)
        for old,name in [(True,'before'),(False,'after')]:
            (d/(name+'.inc')).write_text(code(old))
        sp.run(['g++','-O3','-std=c++20','-I',d,'-I',root/'gpu/shadps4',Path(__file__).with_name('core.cpp'),'-o',d/'case'],check=True)
        sp.run([d/'case',*sys.argv[1:]],check=True)
