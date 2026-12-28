// SPDX-License-Identifier: GPL-2.0-or-later
#include "shader_recompiler/frontend/decode.h"
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <unordered_map>
#include <vector>
#include <string>
#include <cctype>
#include <unistd.h>
#include <stdexcept>
#include <type_traits>
using namespace Shader::Gcn;
namespace fs=std::filesystem;
using namespace std;
static_assert(is_trivially_copyable_v<GcnInst>);
static u32 word(const char* p) {u32 v; memcpy(&v,p,4);return v;}
static vector<GcnInst> dictionary;
static unordered_map<string,u32> indices;
static unordered_map<u64,bool> seen;
static vector<u32> rows;
static u32 count137=0;
static void add(const char* p,size_t size) {
    if(size<40 || word(p)!=0xbeeb03ff) return;
    size_t off=(size_t(word(p+4))+1)*8;
    if(off+28>size || off>262144 || memcmp(p+off,"OrbShdr\7",8)) return;
    auto flags=word(p+off+8), bytes=flags>>8;
    if(((flags&255)!=65 && (flags&255)!=69) || bytes<12 || bytes%4 || bytes>off ||
       word(p+bytes-4)!=0xbf810000) return;
    u64 id; memcpy(&id,p+off+16,8);
    if (!id || seen.contains(id) || count137>=32768 || rows.size()>12000000) return;
    vector<u32> code(bytes/4+8);
    memcpy(code.data(),p,bytes);
    GcnCodeSlice slice(code.data(),code.data()+bytes/4);
    GcnDecodeContext ctx{};
    vector<u32> stream;
    while(!slice.atEnd()) {
        auto start=slice.position();
        auto inst=ctx.decodeInstruction(slice);
        auto len=slice.position()-start;
        if(len<1 || len>4 || slice.position()>code.data()+bytes/4 ||
           inst.src_count>GcnMaxSrcCount || inst.dst_count>GcnMaxDstCount) return;
        string key(reinterpret_cast<const char*>(start),len*4);
        if(dictionary.size()>=300000) return;
        auto [it,fresh]=indices.try_emplace(key,u32(dictionary.size()));
        if(fresh) dictionary.push_back(inst);
        stream.push_back(it->second);
    }
    seen.emplace(id,true);
    rows.insert(rows.end(),{u32(id),u32(id>>32),bytes/4,u32(stream.size())});
    rows.insert(rows.end(),code.begin(),code.end()-8);
    rows.insert(rows.end(),stream.begin(),stream.end());
    ++count137;
}
static string lower(fs::path p) {
    auto s=p.filename().string();
    for(auto& c:s)c=char(tolower((unsigned char)c));
    return s;
}
static fs::path child(fs::path root,const char* name) {
    for(auto& e:fs::directory_iterator(root)) if(lower(e.path())==name)return e.path();
    throw 1;
}
int main(int argc,char** argv) try {
    if(argc!=3) return 1;
    const auto dir=child(child(child(argv[1],"exec"),"wad"),"orbis_le");
    vector<fs::path> files;
    for(auto& e:fs::directory_iterator(dir))
        if(lower(e.path()).ends_with(".wad") && e.is_regular_file()) files.push_back(e.path());
    sort(files.begin(),files.end(),[](auto& a,auto& b){
        auto rank=[](auto& p){auto s=lower(p);return s=="r_perm.wad"?0:s=="r_system.wad"?1:2;};
        return pair(rank(a),a)<pair(rank(b),b);
    });
    constexpr size_t step=8<<20,overlap=262144+28;
    vector<char> buf(step+overlap);
    unsigned scanned=0;
    for(auto& f:files) {
        ifstream in(f,ios::binary);
        if(!in) continue;
        size_t keep=0;
        for(;;){
            in.read(buf.data()+keep,buf.size()-keep);
            size_t got=keep+in.gcount(), end=got==buf.size()?step:got;
            auto p=buf.data();
            while(p<buf.data()+end){
                p=static_cast<char*>(memchr(p,255,buf.data()+end-p));
                if(!p) break;
                if(got-(p-buf.data())>=4 && word(p)==0xbeeb03ff)
                    try{add(p,got-(p-buf.data()));}catch(int){}catch(const out_of_range&){}
                ++p;
            }
            if(got<buf.size())break;
            keep=overlap;memmove(buf.data(),buf.data()+step,keep);
        }
        if(++scanned%32==0) fprintf(stderr,"GOW137 WAD %u/%zu stages=%u\n",scanned,files.size(),count137);
    }
    if(!count137)return 2;
    string tmp=string(argv[2])+".tmp";
    ofstream out(tmp,ios::binary|ios::trunc);
    u32 header[]={0x137c0001,sizeof(GcnInst),count137,u32(dictionary.size()),u32(rows.size())};
    out.write((char*)header,sizeof(header));
    out.write((char*)dictionary.data(),dictionary.size()*sizeof(GcnInst));
    out.write((char*)rows.data(),rows.size()*4);
    out.close();
    if(!out || rename(tmp.c_str(),argv[2]))return 3;
    fprintf(stderr,"GOW137 prepared WAD=%u GCN=%u instructions=%zu\n",scanned,count137,dictionary.size());
    printf("%u\n",count137);
    return 0;
} catch(...) {return 4;}
