#include<bits/stdc++.h>
using namespace std;
using u32=uint32_t;using u8=uint8_t;
namespace boost::container{
template<typename T,int N>struct small_vector{
 T data_[N];unsigned n=0;
 auto size()const{return n;}bool empty()const{return !n;}
 T& emplace_back(){assert(n<N);return data_[n++]=T{};}
 auto& operator[](unsigned i)const{return data_[i];}
 bool operator==(const small_vector&b)const{return n==b.n&&equal(data_,data_+n,b.data_);}
};}
namespace AmdGpu{
using NumberClass=int;using CompMapping=u32;using NumberConversion=u32;
enum class NumberFormat{Float,Srgb,Uint};enum class ImageType{Color2D,Color3D};
bool IsInteger(NumberFormat f){return f==NumberFormat::Uint;}
struct Sharp{
 u32 x;bool swizzle_enable,add_tid_enable,force_unnormalized,force_degamma;
 u32 index_stride,element_size,width,height;
 operator bool()const{return x!=0;}
 u32 GetStride()const{return x%512;}u32 GetDataFmt()const{return x%32;}
 NumberFormat GetNumberFmt()const{return NumberFormat(x%3);}
 u32 DstSelect()const{return x%16;} u32 GetNumberConversion()const{return x%7;}
 ImageType GetViewType(bool a)const{return ImageType((x+a)%2);}bool IsCube()const{return x%4==2;}
};
using Image=Sharp;using Sampler=Sharp;using Buffer=Sharp;
}
namespace Shader{
enum class SwStage{Fragment,Compute,Vertex};
namespace Gcn{using FetchShaderData=int;}
struct Profile{};namespace Backend{using Bindings=u32;}
using RuntimeInfo=array<u32,32>;
struct Desc{
 AmdGpu::Sharp s{};bool is_formatted=false,is_written=false,is_array=false;
 auto GetSharp(const auto&)const{return s;}u32 NumBindings(const auto&)const{return 1+s.x%2;}
};
struct Info{
 SwStage sw_stage=SwStage::Fragment;bool has_fetch_shader=false;
 vector<Desc>buffers,images,fmasks,samplers;
};
}
#include HEADER
using namespace Shader;
using Spec=StageSpecialization;
unsigned constructions=0,index120=0;
__attribute__((noinline)) bool check(const Spec& last,const Info& info,const RuntimeInfo& rt,unsigned start){
#if ADAPTIVE
 if(adaptive(&state[index120],last,info,rt,start))return true;
#elif DIRECT
 if(last.Matches111(info,rt,start))return true;
#endif
 ++constructions;
 return last==Spec(info,rt,{},start);
}
struct Recorder {
 mt19937 g;
 vector<Info> I;
 RuntimeInfo rt{};vector<Spec> specs;
 Recorder():g(8345),I(64){
 for(auto&i:I){
 i.sw_stage=SwStage(g()%2);
 i.buffers.resize(1+g()%6);i.images.resize(1+g()%12);i.samplers.resize(i.images.size());
 for(auto* list:{&i.buffers,&i.images,&i.samplers})for(auto&d:*list){
 d.is_formatted=g()%2;d.is_written=g()%2;d.is_array=g()%2;
 auto&s=d.s;s.x=g()%100;s.swizzle_enable=g()%2;s.add_tid_enable=g()%2;s.force_unnormalized=g()%2;s.force_degamma=g()%2;s.index_stride=g()%4;s.element_size=g()%4;}}

 specs.reserve(64);for(auto&i:I)specs.emplace_back(i,rt,Profile{},3);
 }
 int operator()(vector<unsigned>&ks){
 int hits=0;
 for(auto k:ks){index120=k;I[k].images[0].s.x+=(k<3);hits+=check(specs[k],I[k],rt,3);I[k].images[0].s.x-=(k<3);}
 return hits;
 }
};