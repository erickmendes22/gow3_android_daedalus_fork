"""Count statically declared buffer slots in matched modules. No address inference."""
from collections import Counter
import csv,struct,sys,re
from pathlib import Path
from functools import lru_cache

@lru_cache(None)
def slots(path):
    if not path.is_file():
        return None
    data=path.read_bytes()
    words=struct.unpack('<%dI'%(len(data)//4),data)
    assert words[0]==0x07230203
    i=5
    names={}
    bindings={}
    buffers=set()
    while i<len(words):
        n,op=divmod(words[i],65536)
        assert n and i+n<=len(words)
        if op==5:
            names[words[i+1]]=data[4*(i+2):4*(i+n)].split(b'\0')[0]
        if op==71 and words[i+2]==33:
            bindings[words[i+1]]=words[i+3]
        if op==59 and words[i+3] in (2,12):
            buffers.add(words[i+2])
        i+=n
    # DefineBuffers emits multiple alias variables for differently typed
    # reads of one buffer. Count each guest descriptor once, no special buffers.
    return sorted({bindings[x] for x in buffers.intersection(bindings)
                   if re.fullmatch(rb"ssbo_[0-9]+",names.get(x,b""))})

def collect(log,modules,stream=None):
    stats={}
    for path in sorted(log.glob('work55-*.csv')):
        with path.open() as f:
            for r in csv.DictReader(f):
                if r['kind'] not in ('draw','dispatch','dispatch_indirect'):continue
                s=stats.setdefault(int(r['frame']),Counter())
                calls=int(r['calls'])
                s['calls']+=calls
                matched=True
                for stage in ('vs','ps_or_cs'):
                    key=r[stage][-8:]
                    if not key or not int(key,16): continue
                    folder='single' if stage=='vs' and r['path59']=='2' else 'ref.out'
                    count=slots(modules/folder/(key+'_0'))
                    if count is None:matched=False
                    else:
                        s['declared']+=len(count)*calls
                        if stream and count:
                            for _ in range(calls):
                                for binding in count:
                                    print(r["frame"],stage,key,binding,file=stream)
                if matched:s['matched']+=calls
    return stats

if __name__=='__main__':
    stream=open(sys.argv[3],'w') if len(sys.argv)>3 else None
    for k,s in sorted(collect(Path(sys.argv[1]),Path(sys.argv[2]),stream).items()):
        print(k,s['calls'],s['matched'],s['declared'],sep=',')
