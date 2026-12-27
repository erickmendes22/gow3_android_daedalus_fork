from pathlib import Path
import subprocess
import tempfile
import unittest


class R93(unittest.TestCase):
    def test_visibility(self):
        patch = Path(__file__).resolve().parents[1] / 'tools/android/bionic/gow2018-r93.patch'
        added = '\n'.join(line[1:] for line in patch.read_text().splitlines() if line.startswith('+'))
        end = '} // namespace Gow93'
        code = added[added.index('namespace Gow93 {'):added.index(end)+len(end)]
        source = '''
#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstring>
#include <cstdint>
#include <random>
''' + code + '''
int main() {
    using Gow93::outside;
    float l[6]={1,1,1,-.5f,-.5f,-.5f};
    float m[12]={1,0,0,0,0,1,0,0,0,0,1,0};
    float p[16]={1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};
    for(int i=0;i<10000;i++) {
        m[3]=i%2 ? 3 : 0;
        assert(outside(l,m,p)==bool(i%2));
    }
    m[3]=1.5f;
    assert(!outside(l,m,p));
    m[3]=4; p[15]=0; p[14]=1;
    assert(!outside(l,m,p));
    m[3]=0; m[11]=-4;
    assert(!outside(l,m,p));
    p[0]=NAN; assert(!outside(l,m,p));
    p[0]=1; m[1]=INFINITY; assert(!outside(l,m,p));
    for(unsigned at : {32u,36u}) {
        float flat[64]={}, ring[52]={}, guest[52]={};
        float identity[16]={1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};
        unsigned index=1;
        std::memcpy(flat+at+1,&index,4);
        std::memcpy(flat+at+2,l,sizeof(l));
        std::memcpy(flat+at+12,identity,sizeof(identity));
        std::memcpy(ring+26,identity,48);
        std::memcpy(guest,ring,sizeof(ring));
        guest[29]=9;
        bool tested;
        auto check=[&](float* src,unsigned bytes,unsigned base=0){
            return Gow93::snapshot(flat,sizeof(flat),src,bytes,at,base,tested);
        };
        assert(check(guest,208) && tested);
        assert(!check(ring,208) && tested);
        assert(!check(nullptr,208) && !tested);
        assert(!check(guest,207) && !tested);
        assert(!check(guest,208,1) && !tested);
        assert(!Gow93::snapshot(flat,120,guest,208,at,0,tested) && !tested);
        ring[29]=1.7f;
        assert(!check(ring,208) && tested);
        ring[29]=9;
        assert(check(ring,208) && tested);
        ring[29]=0;
        assert(!check(ring,208) && tested);
    }
    std::mt19937 gen(937);
    std::uniform_real_distribution<float> val(-3,3), unit(0,1);
    int rejected=0;
    for(int n=0;n<100000;n++) {
        for(auto& v:l) v=val(gen);
        for(auto& v:m) v=val(gen);
        for(auto& v:p) v=val(gen);
        if(!outside(l,m,p)) continue;
        ++rejected;
        unsigned common=31;
        for(int k=0;k<16;k++) {
            float a[3],b[3],c[4];
            for(int i=0;i<3;i++) a[i]=l[i+3]+l[i]*(k<8 ? float((k>>i)&1) : unit(gen));
            auto dot=[](float* r,float* x) {return r[3]+r[2]*x[2]+r[1]*x[1]+r[0]*x[0];};
            for(int i=0;i<3;i++) b[i]=dot(m+4*i,a);
            for(int i=0;i<4;i++) c[i]=dot(p+4*i,b);
            common &= (c[3]<0) | ((c[0]<-c[3])<<1) | ((c[0]>c[3])<<2)
                    | ((c[1]<-c[3])<<3) | ((c[1]>c[3])<<4);
        }
        assert(common);
    }
    assert(rejected>1000);
}
'''
        with tempfile.TemporaryDirectory() as tmp:
            exe = str(Path(tmp) / 'check')
            for mode in ('off', 'fast'):
                subprocess.run(['c++','-std=c++20','-O2','-ffp-contract='+mode,
                                '-x','c++','-','-o',exe], input=source, text=True, check=True)
                subprocess.run([exe], check=True)
