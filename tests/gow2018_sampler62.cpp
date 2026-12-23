#include "../gpu/shadps4/video_core/texture_cache/gow62_sampler.h"
#include <cassert>
int main() {
   for(float req:{1.f,2.f,4.f,8.f,16.f})
      for(float max:{1.f,2.f,4.f,8.f,16.f})
         for(float lim:{0.f,1.f,2.f,4.f}) {
            assert(Gow62::cap(req,max,lim,false)==std::clamp(req,1.f,max));
            auto n=Gow62::cap(req,max,lim,true);
            assert(n>=1.f && n<=max && n<=req && (lim==0 || n<=lim));
         }
   assert(Gow62::mip_bias("1")==.5f && Gow62::mip_bias("2")==1.f);
   assert(Gow62::mip_bias(nullptr)==0 && Gow62::mip_bias("99")==0);
   assert(Gow62::aniso_cap(nullptr)==0 && Gow62::aniso_cap("16")==0);
}
