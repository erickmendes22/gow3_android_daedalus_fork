import pathlib, subprocess, tempfile, unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
VK = ROOT/'gpu/shadps4/video_core/renderer_vulkan'
SDK = ROOT/'gpu/third_party/fsr-vulkan'
SRC = pathlib.Path('upstream/ffx-1.1.4/sdk/src/backends/vk/ffx_vk.cpp')
PATCH = ROOT/'gpu/patches/fsr-vulkan/zz-gow2018-uma.patch'

class Fsr104(unittest.TestCase):
    def test_spatial_fallback(self):
        s = (VK/'vk_presenter.cpp').read_text()
        self.assertIn("spatial2018 && !upscaled && !frame->is_hdr",s)
        self.assertIn("if (!native_android || spatial)",s)
        self.assertIn("image_size = vk::Extent2D{frame->width, frame->height}",s)
        t = (VK/'vk_temporal_upscaler.cpp').read_text()
        self.assertIn("gow_fsr && create_result == FFX_VK_PORTABLE_ERROR_BACKEND",t)

    @unittest.skipUnless((SDK/SRC).exists(), "requires pinned FSR submodule")
    def test_memory_types(self):
        with tempfile.TemporaryDirectory() as d:
            p = pathlib.Path(d)/SRC
            p.parent.mkdir(parents=True)
            p.write_bytes((SDK/SRC).read_bytes())
            if 'GOW2018 FSR memory bits' not in p.read_text():
                subprocess.run(['git','apply',PATCH],cwd=d,check=True)
            s = p.read_text().split('uint32_t findMemoryTypeIndex(',1)[1].split('VkBufferUsageFlags ffxGetVKBufferUsageFlags',1)[0]
            test = r"""
#include <cassert>
#include <cstdio>
#include <cstdint>
using VkPhysicalDevice = void*;
using VkMemoryPropertyFlags = unsigned;
using VkBool32 = unsigned;
struct VkMemoryRequirements {unsigned memoryTypeBits;};
struct Type {unsigned propertyFlags;};
struct VkPhysicalDeviceMemoryProperties {unsigned memoryTypeCount; Type memoryTypes[4];};
VkPhysicalDeviceMemoryProperties table;
void vkGetPhysicalDeviceMemoryProperties(void*, VkPhysicalDeviceMemoryProperties* p){*p=table;}
#define FFX_ASSERT assert
enum { VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT=1,VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT=2,
 VK_MEMORY_PROPERTY_HOST_COHERENT_BIT=4,VK_MEMORY_PROPERTY_LAZILY_ALLOCATED_BIT=16,
 VK_MEMORY_PROPERTY_PROTECTED_BIT=32,VK_MEMORY_PROPERTY_DEVICE_COHERENT_BIT_AMD=64 };
uint32_t findMemoryTypeIndex(""" + s + r"""
int main(){
 unsigned f=0;
 auto pick=[&](unsigned bits,unsigned req=1){return findMemoryTypeIndex(&table,{bits},req,0,f);};
 table={4,{{7},{3},{1},{65}}};
 assert(pick(3)==0 && f==7);
 assert(pick(2)==1 && f==3);
 assert(pick(15)==2 && f==1);
 assert(pick(8)==UINT32_MAX);
 assert(pick(7,2)==0 && f==7);
 table={3,{{17},{33},{2}}};
 assert(pick(7)==UINT32_MAX);
}"""
            exe=pathlib.Path(d)/'mem'
            subprocess.run(['g++','-std=c++20','-x','c++','-','-o',exe],input=test,text=True,check=True)
            subprocess.run([exe],check=True)
