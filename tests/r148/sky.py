"""Check the actual instruction emitter using synthetic values. No game module required."""
import os, subprocess as sp, tempfile, struct
from pathlib import Path
root=Path(__file__).resolve().parents[2]
code=(root/'gpu/shadps4/video_core/renderer_vulkan/gow57_schedule.h').read_text()
body=code[code.index('    std::vector<W> ops,constants;',code.index('inline bool sky95(')):code.index('    auto out=code;',code.index('inline bool sky95('))]
fixture=code[:code.index('inline bool movable')]+'''
bool fixture(){
    W code[]={0,0,0,1125};
'''+body+'''
    fwrite(constants.data(),4,constants.size(),stdout);
    fwrite(ops.data(),4,ops.size(),stdout);
    return true;
}
}
int main(){ return Gow57::fixture()?0:1; }
'''
def parse(data):
    words=struct.unpack('<%dI'%(len(data)//4),data)
    pc=0
    ops=[]
    while pc<len(words):
        n=words[pc]>>16
        assert n>0 and pc+n<=len(words)
        ops.append((words[pc]&65535,words[pc+1:pc+n]))
        pc+=n
    return ops
def run(ops,w,h,x,y,donors,tag=True,initial=(0.,0.,0.,7.)):
    labels={a[0]:i for i,(op,a) in enumerate(ops) if op==248}
    r={31:0.,30:0,173:x,174:y,175:(x,y),490:initial,487:487,97:97}
    pc=0
    cur=117
    fetches=0
    while pc<len(ops):
        op,a=ops[pc];pc+=1
        if op==247:continue
        if op==248:
            prev,cur=cur,a[0];continue
        if op in (249,250):
            pc=labels[a[0] if op==249 else a[1] if r[a[0]] else a[2]]
            continue
        t,d,*b=a
        assert d not in r
        if op==43:v=struct.unpack('<f',struct.pack('<I',b[0]))[0] if t==8 else b[0]
        elif op==245:v=r[dict(zip(b[1::2],b[::2]))[prev]]
        elif op==61:v=r[b[0]]
        elif op==95:
            u,vv=r[b[1]]
            assert 0<=u<w and 0<=vv<h
            if r[b[0]]==97:v=(1.,.6,0.,0.) if tag else (0.,0.,0.,0.)
            else:
                fetches+=1
                v=donors.get((u,vv),initial)
        elif op==80:v=tuple(r[k] for k in b)
        elif op==81:v=r[b[0]][b[1]]
        elif op==82:
            c=list(r[b[1]]);c[b[2]]=r[b[0]];v=tuple(c)
        elif op==169:
            c=r[b[0]]
            if isinstance(c,tuple):assert len(set(c))==1;c=c[0]
            v=r[b[1] if c else b[2]]
        else:
            l,q=map(r.get,b)
            if op==129:v=tuple(i+j for i,j in zip(l,q)) if t==20 else l+q
            elif op==142:v=tuple(i*q for i in l)
            elif op==136:v=l/q
            elif op==166:v=l or q
            elif op==167:v=l and q
            elif op in (176,184):v=l<q
            elif op==180:v=l==q
            elif op==186:v=l>q
            elif op==128:v=l+q
            elif op==130:v=(l-q)&0xffffffff
            else:raise AssertionError(op)
        r[d]=v
    return v,fetches
programs={}
with tempfile.TemporaryDirectory() as folder:
    exe=Path(folder)/'emitter'
    sp.run(['c++','-std=c++20','-x','c++','-','-o',exe],input=fixture,text=True,check=True)
    for w,h in [(640,360),(754,424),(854,480),(960,540),(1280,720),(1920,1080)]:
        ops=parse(sp.check_output([exe],env={'GOW148_SKY_NATIVE':f'{w}x{h}'}))
        programs[w,h]=ops
        step=(13*h+360)//720
        a,b=(.1,.2,.3,10000.),(.3,.4,.5,-10000.)
        for x,y,s in [(0,0,1),(w-1,h-1,-1)]:
            for factor,cost in [(1,4),(2,12),(4,20),(8,28)]:
                donors={(x+s*step*factor,y):a}
                assert run(ops,w,h,x,y,donors)==(a,cost)
                assert run(ops,w,h,x,y,donors,False)[1]==0
                assert run(ops,w,h,x,y,donors,initial=a)==(a,0)
            assert run(ops,w,h,x,y,{})==((0.,0.,0.,7.),28)
        v,n=run(ops,w,h,step,0,{(0,0):a,(2*step,0):b})
        assert abs(v[3])==10000 and abs(v[0]-.2)<1e-6 and n==4
        stale=(.014,.021,.025,350.)
        dim=(.014,.021,.025,10000.)
        pair={(step,0):a,(0,step):a}
        assert run(ops,w,h,0,0,pair,initial=stale)==(a,4)
        assert run(ops,w,h,0,0,pair,initial=dim)==(a,4)
        assert run(ops,w,h,0,0,{(step,0):a},initial=dim)==(dim,28)
        assert run(ops,w,h,0,0,pair,False,stale)==(stale,0)
        assert run(ops,w,h,0,0,pair,False,dim)==(dim,0)
        assert run(ops,w,h,0,0,{},initial=stale)==(stale,28)
        assert run(ops,w,h,0,0,{},initial=dim)==(dim,28)
        # A far-depth fallback is not proof that the ring found a pair.
        for x,y,s in [(0,0,1),(w-1,h-1,-1)]:
            for factor,cost in [(1,4),(2,12),(4,20),(8,28)]:
                d=s*step*factor
                valid={(x+d,y):a,(x,y+d):a}
                assert run(ops,w,h,x,y,valid,initial=dim)==(a,cost)
                assert run(ops,w,h,x,y,valid,False,dim)==(dim,0)
                assert run(ops,w,h,x,y,{(x+d,y):a},initial=dim)==(dim,28)
                assert run(ops,w,h,x,y,{(x+d,y):a,(x,y+d):stale},initial=dim)==(dim,28)
        print(w,h,'OK')
