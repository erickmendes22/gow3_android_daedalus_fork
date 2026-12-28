from pathlib import Path
import sys
for v in sys.argv[1:]:
 root=Path('v'+v)
 if v=='120':root=Path(__import__('os').environ['GPUROOT'])
 s=(root/('shader_recompiler/' if v=='120' else '')/'specialization.h').read_text()
 pipe=(root/('video_core/renderer_vulkan/' if v=='120' else '')/'vk_pipeline_cache.cpp').read_text()
 s=s[s.index('namespace Shader {'):]
 s=s[:s.index('        fetch_shader_data = Gcn::ParseFetchShader')] +s[s.index('        u32 binding{};\n        ForEachSharp'):]
 s=s[:s.index('        // Initialize runtime_info')] +s[s.index('    }\n\n    void ForEachSharp'):]
 s=s[:s.index('    void Serialize')]+'};\n}\n'
 if 'last.spec.Matches111' in pipe:
  s+='#define DIRECT 1\n'
 else:s+='#define DIRECT 0\n'
 if v=='120':
  body=pipe[pipe.index('        if (program->direct_cooldown)'):pipe.index('    auto spec = Shader::StageSpecialization',pipe.index('        if (program->direct_cooldown)'))]
  body=body[:body.index('            info.AddBindings')]+'            return true;\n'+body[body.index('        } else if (++program->direct_misses'):].rsplit('    }',1)[0]
  body=body.replace('last.module && last.spec.MatchesBound120(info, runtime_info, binding)','last.MatchesBound120(info,rt,start)')
  s+='#define ADAPTIVE 1\nstruct Adaptive {u8 direct_cooldown{},direct_misses{};};\nAdaptive state[64];\nbool adaptive(Adaptive *program,const Shader::StageSpecialization& last,const Shader::Info& info,const Shader::RuntimeInfo&rt,unsigned start){\n'+body+' return false; }\n'
 Path('spec'+v+'.inc').write_text(s)
