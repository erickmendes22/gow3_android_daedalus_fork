from pathlib import Path
import subprocess
import tempfile
import unittest


class Texture115(unittest.TestCase):
    def test_cache_lifetime(self):
        root = Path(__file__).resolve().parents[1]
        source = (root/'gpu/shadps4/video_core/texture_cache/texture_cache.cpp').read_text()
        check = source[source.index('    const auto still_exact'):source.index('    if ((cached.generation')]
        guard = source[source.index('        // Evicting either half'):source.index('        const bool download = image.SafeToDownload();',source.index('        // Evicting either half'))]
        code = r"""
#include <cassert>
#include <cstdio>
struct Info {int guest_address=5,guest_size=4,size=3,pixel_format=7;};
enum ImageFlagBits {Registered=1,Aliased=2};
bool True(int f){return f!=0;}
struct Image {Info info;int flags=3,alias_generation=0,uid=0;};
struct Pool{
    Image items[4];
    Image& operator[](int i){assert(items[i].uid);return items[i];}
} slot_images;
bool IsLiveImage(int i,int uid){return i && slot_images.items[i].uid==uid;}
struct State {int backing=1,writer=2,backing_uid=41,writer_uid=42;} authority;
struct Iter {
    int index;
    State& value() const{return authority;}
    bool operator!=(Iter other) const{return index!=other.index;}
};
struct Map {Iter find(int){return {1};} Iter end(){return {0};}} alias_states;
bool reclaim(int image_id){
    auto& image=slot_images[image_id];
""" + guard + r"""
    return true;
}
int main(){
    struct Entry {int image_id=1,cached_uid=41,view_mip=-1,view_slice=-1;} cached;
    Info info;
""" + check + r"""
    assert(!still_exact());
    auto& slot=slot_images.items[1];
    slot.uid=41;
    assert(still_exact());
    slot.flags=0;
    assert(!still_exact());
    slot.flags=3;
    slot.uid=55;
    assert(!still_exact());
    slot.uid=41;
    slot_images.items[2].uid=42;
    slot_images.items[2].alias_generation=2;
    slot_images.items[3].uid=43;
    assert(!reclaim(1) && !reclaim(2) && reclaim(3));
    slot.alias_generation=2;
    assert(reclaim(1) && reclaim(2));
    slot.alias_generation=1;
    slot_images.items[2].uid=0;
    assert(reclaim(1));
}
"""
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp)/'texture'
            subprocess.run(['c++','-std=c++20','-x','c++','-','-o',exe],input=code,text=True,check=True)
            subprocess.run([exe],check=True)

    def test_material_variant_matches_depth_policy(self):
        root = Path(__file__).resolve().parents[1]
        patch = (root/'tools/android/bionic/gow2018-r59.patch').read_text()
        start = patch.index('const bool pair59 = !needs_square_pass')
        end = patch.index('SetObjectName(device, *pipeline', start)
        self.assertIn('auto alt = device.createGraphicsPipelineUnique(pipeline_cache,info59);',
                      patch[start:end])
        self.assertIn("Gow59V::pipeline89",patch[start:end])
        self.assertIn("if (pair59 && !single59) alternate59();",patch[start:end])
        self.assertIn("single59.reset()",patch[start:end])
        self.assertNotIn('eFailOnPipelineCompileRequired',patch[start:end])
        self.assertIn('alt59 : pipeline->Handle()',patch)
