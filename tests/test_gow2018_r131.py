"""Exercise the patched R120 lookup with the actual UBO classifier."""
from pathlib import Path
import tempfile
import unittest
from test_gow2018_r130 import overlay, execute, ROOT

def fixture(tree):
    shader = tree / 'gpu/shadps4/shader_recompiler'
    source = (shader/'specialization.h').read_text()
    source = source[source.index('namespace Shader {'):]
    source = source[:source.index('        // Initialize runtime_info')] + source[source.index('    }\n\n    void ForEachSharp'):]
    source = source[:source.index('    void Serialize')] + '};\n}\n'
    info = (shader/'info.h').read_text()
    classify = info[info.index("inline u8 UniformCandidate131"):].split("\n} // namespace Shader")[0]
    t = (ROOT/'tests/gow120_lookup.cpp.in').read_text()
    t = t.replace('struct Sharp{','struct Sharp{ uint64_t base_address=256; u32 num_records=64;')
    t = t.replace('struct Profile{};', '''
using u64=uint64_t;
namespace IR { enum Type : unsigned { Void=0,U32=512,F32=4096 }; }
bool True(unsigned v){return v!=0;}
enum class BufferType { Guest, Other };
struct Profile { unsigned uniform_buffer_level=2,uniform_buffer_slots=12,
    uniform_buffer_alignment=64,uniform_buffer_max_range=65536; bool uniform_adreno840=false; };''')
    t = t.replace('struct Desc{','struct Desc{ BufferType buffer_type=BufferType::Guest; unsigned used_types=512;')
    t = t.replace('struct Info{','struct Info{ u64 pgm_hash=0;')
    t = t.replace('using RuntimeInfo=array<u32,32>;', '''
struct RuntimeInfo : array<u32,32> {
    struct {struct {u32 step_rate_0{},step_rate_1{};} vs;} sw;
};''')
    t = t.replace('using FetchShaderData=int;', '''
struct VertexAttribute {
    enum InstanceIdType : u8 { None, OverStepRate0, OverStepRate1, Plain };
    InstanceIdType rate{};
    u8 inst_offset{},data_format{},num_format{},slot{},a{},b{},c{},d{};
    auto GetStepRate()const{return rate;}
    auto GetSharp(const auto& i)const{return i.buffers[slot].s;}
    bool operator==(const VertexAttribute&)const=default;
};
struct FetchShaderData {
    int vertex_offset_sgpr{}, instance_offset_sgpr{};
    vector<VertexAttribute> attributes;
    bool operator==(const FetchShaderData&)const=default;
};
inline optional<FetchShaderData> live;
auto ParseFetchShader(const auto& i){return i.has_fetch_shader ? live : nullopt;}
auto CachedFetch131(const auto&){return live ? &*live : nullptr;}
''').replace('using Image=Sharp;', 'int GetNumberClass(NumberFormat f){return int(f);} using Image=Sharp;')
    t = t.replace('#include HEADER','namespace Shader { using BufferResource=Desc;\n'+classify+'\n}\n'+source)
    return t.replace('SwStage(g()%2)','SwStage(g()%3)').replace('MatchesBound120(i,t,start)','MatchesBound120(i,t,start,{})').replace('MatchesBound120(saved,t,start)','MatchesBound120(saved,t,start,{})').replace('MatchesBound120(I[k],rt,3)','MatchesBound120(I[k],rt,3,{})')

class R131(unittest.TestCase):
    def test_fast_hit(self):
        with tempfile.TemporaryDirectory() as tmp:
            overlay(Path(tmp))
            cpp = fixture(Path(tmp))
        execute(cpp[:cpp.rindex('}')] + r"""
    Info i;
    i.buffers.resize(1);
    auto& d=i.buffers[0];
    d.s.x=1;
    for(auto stage : {SwStage::Vertex,SwStage::Fragment,SwStage::Compute}) {
        i.sw_stage=stage;
        for(unsigned level=0;level<3;level++) {
            Profile p{level};
            for(unsigned size : {1,4096,4097,65536,65537}) {
                d.s.num_records=size;
                Spec cached(i,rt,p,3);
                for(unsigned next : {1,4096,4097,65536,65537}) {
                    d.s.num_records=next;
                    auto direct=cached.MatchesBound120(i,rt,3,p);
                    assert(direct==(cached==Spec(i,rt,p,3)));
                    d.s.base_address=260;
                    assert(cached.MatchesBound120(i,rt,3,p)==(cached==Spec(i,rt,p,3)));
                    d.s.base_address=256;
                }
            }
        }
    }
    i.sw_stage=SwStage::Vertex;
    i.has_fetch_shader=true;
    d.s.num_records=128;
    Gcn::live.emplace().attributes.resize(4);
    for(int n=0;n<4;n++) Gcn::live->attributes[n].rate=Gcn::VertexAttribute::InstanceIdType(n);
    Spec old(i,rt,{},3);
    assert(old.MatchesBound120(i,rt,3,{}));
    d.s.x=2;
    assert(!old.MatchesBound120(i,rt,3,{}));
    d.s.x=1;
    Gcn::live->attributes[2].data_format=1;
    assert(!old.MatchesBound120(i,rt,3,{}));
    Gcn::live.reset();
    assert(!old.MatchesBound120(i,rt,3,{}));
}
""")
