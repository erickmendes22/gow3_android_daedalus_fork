from pathlib import Path
import re,sys
base=Path(__import__('os').environ['GPUROOT'])
for v in sys.argv[1:]:
 old=v!='120'
 p=Path('v'+v) if old else Path('v'+v)
 p.mkdir(exist_ok=True)
 s=(p/'texture_cache.cpp' if old else base/'video_core/texture_cache/texture_cache.cpp').read_text()
 a=s.index('void TextureCache::GarbageCollectImages()')
 s=s[a:s.index('// gow3: evictions under memory pressure',a)]
 s=s[min(s.index('    if (total_used_memory < trigger_gc_memory)'),*[s.index(x) if x in s else len(s) for x in ('    static const bool keep116','    if (Gow118::enabled()')]):]
 s=re.sub('std::chrono::duration_cast<std::chrono::seconds>.*?epoch\\(\\)\\).count\\(\\)','now',s,flags=re.S)
 s=s.replace('std::chrono::duration_cast<Slice>(elapsed).count()', 'now8').replace('std::chrono::duration_cast<std::chrono::seconds>(elapsed).count()', 'now')
 (p/'gc.inc').write_text(s)
 if not old:(p/'gow116_memory.h').write_bytes((base/'video_core/renderer_vulkan/gow116_memory.h').read_bytes())
 if v in ['110','114']:(p/'gow116_memory.h').write_text('namespace Gow116{struct Recent{};}')
