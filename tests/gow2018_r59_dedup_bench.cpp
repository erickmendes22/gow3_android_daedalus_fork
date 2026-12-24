// Synthetic no-hit benchmark for the R59 push/descriptor dedup path.
// The log-shaped run uses 500k draws; R70 samples about 1.5k-2.4k draws
// every 23 frames. The keys are intentionally unique, matching zero hits.
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
struct Desc { uint64_t last{}; std::array<uint64_t,512> key{},trial{}; unsigned size{},used{}; bool valid{true};
 void begin(){used=0;valid=true;} void add(uint64_t v){if(used>=trial.size()){valid=false;return;}trial[used++]=v;}
 bool same(uint64_t l,bool eligible){if(!valid||!eligible||!l||!used){size=0;return false;}const bool hit=size==used&&last==l&&std::memcmp(key.data(),trial.data(),used*8)==0;if(!hit){std::memcpy(key.data(),trial.data(),used*8);size=used;last=l;}return hit;} };
struct Push {uint64_t layout{};std::size_t size{};unsigned char bytes[256]{};
 bool repeated(uint64_t l,const unsigned char* p,std::size_t n){if(!l||!p||!n||n>sizeof(bytes)){size=0;return false;}if(size==n&&layout==l&&std::memcmp(p,bytes,n)==0)return true;std::memcpy(bytes,p,n);size=n;layout=l;return false;}};
static volatile uint64_t sink=0;
template<bool Dedup> double Run(uint64_t draws){Desc d;Push p;std::array<unsigned char,128> constants{};uint64_t hits=0;const auto start=std::chrono::steady_clock::now();
 for(uint64_t i=0;i<draws;++i){for(std::size_t j=0;j<constants.size();++j)constants[j]=static_cast<unsigned char>((i*37+j*19)&255);d.begin();if constexpr(Dedup){hits+=p.repeated(1,constants.data(),constants.size());for(unsigned j=0;j<24;++j)d.add((i<<8)|j);}hits+=d.same(1,Dedup);sink=sink+constants[i&127]+hits;}
 return std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();}
int main(){constexpr uint64_t draws=500000;std::array<double,7> on{},off{};for(unsigned i=0;i<on.size();++i){on[i]=Run<true>(draws);off[i]=Run<false>(draws);}std::sort(on.begin(),on.end());std::sort(off.begin(),off.end());const double saved=on[3]-off[3];std::printf("R59 synthetic no-hit draws=%llu dedup=%.3fms bypass=%.3fms saved=%.3fms hits=0\n",static_cast<unsigned long long>(draws),on[3],off[3],saved);return saved>1.0?0:1;}