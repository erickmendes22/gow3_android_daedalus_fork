// SPDX-License-Identifier: GPL-2.0-or-later
#include <cassert>
#include <cstdint>
#include <cstddef>
#include <cstdlib>
#include <cstring>
#define VKAPI_ATTR
#define VKAPI_CALL
using VkDevice=int;
using VkResult=int;
using VkShaderModule=int;
using VkAllocationCallbacks=int;
using PFN_vkVoidFunction=void(*)();
constexpr int VK_SUCCESS=0,VK_ERROR_DEVICE_LOST=-4,VK_ERROR_INITIALIZATION_FAILED=-3;
struct VkShaderModuleCreateInfo {size_t codeSize; const uint32_t* pCode;};
static int calls,fail;
static VkShaderModuleCreateInfo original,expected;
static int create(int,const VkShaderModuleCreateInfo* ci,const int*,int*){
    auto want=calls++?original:expected;
    assert(ci->codeSize==want.codeSize && !memcmp(ci->pCode,want.pCode,want.codeSize));
    return calls==1?fail:0;
}
using PFN_vkCreateShaderModule=decltype(&create);
struct Dispatch{
    PFN_vkVoidFunction vkGetDeviceProcAddr(int,const char*){return reinterpret_cast<PFN_vkVoidFunction>(&create);}
} dispatcher;
#define VULKAN_HPP_DEFAULT_DISPATCHER dispatcher
#include "gow113_fsr.h"
int main(){
    unsetenv("GOW115_EXPERIMENTAL_FSR");
    unsetenv("GOW113_NO_ACCUM");
    for(int i=0;i<48;i++){
        std::vector<uint32_t> a,b;
        for(auto* v:{&a,&b}){
            uint32_t n;
            assert(fread(&n,4,1,stdin)==1);
            v->resize(n);
            assert(fread(v->data(),4,n,stdin)==n);
        }
        original={a.size()*4,a.data()};
        expected={b.size()*4,b.data()};
        unsetenv("GOW126_NO_AXIS");
        for(int result:{0,-3,-4}){
            calls=0;fail=result;
            assert(Gow113::Module(0,&original,nullptr,nullptr)==(result==-4?-4:0));
            assert(calls==(result==-3?2:1));
        }
        setenv("GOW126_NO_AXIS","1",1);
        expected=original;calls=fail=0;
        assert(!Gow113::Module(0,&original,nullptr,nullptr) && calls==1);
    }
}
