"""Check the applied image descriptor guard with a host stand-in."""
from pathlib import Path
import subprocess as sp
import sys

out = Path(sys.argv[1]).resolve()
root = out/'candidate/gpu/shadps4/video_core/texture_cache'
source = (root/'image.cpp').read_text()
guard = source[source.index('template<class CI>\nstatic bool Match138'):source.index('void UniqueImage::Prepare138')]
fields = 'sType flags imageType format extent.width extent.height extent.depth mipLevels arrayLayers samples tiling usage sharingMode initialLayout pNext queueFamilyIndexCount'.split()
(out/'descriptor.cpp').write_text("""
#include <cassert>
struct CI {
    unsigned sType,flags,imageType,format;
    struct { unsigned width,height,depth; } extent;
    unsigned mipLevels,arrayLayers,samples,tiling,usage,sharingMode,initialLayout,pNext,queueFamilyIndexCount;
};
""" + guard + """
int main(){
    CI a{};
    a.extent={8192,4096,1};
    for(auto fmt : {100u,126u}){
        a.format=fmt;
        assert(Match138(a,a));
""" + ''.join('        { auto b=a; ++b.'+field+'; assert(!Match138(a,b) && !Match138(b,a)); }\n' for field in fields) + """
        auto b=a; b.pNext=1; assert(!Match138(b,b));
        b=a; b.queueFamilyIndexCount=1; assert(!Match138(b,b));
    }
}
""")
sp.run(['g++','-std=c++20','-include','initializer_list',out/'descriptor.cpp','-o',out/'descriptor'],check=True)
sp.run([out/'descriptor'],check=True)
print('Both formats matched, all 16 descriptor mutations rejected in both directions')
