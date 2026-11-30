"""Unified Bionic FPS policy; no dependency on the physical display rate."""
TARGETS = ('30', '60', '120', '240')

def selected(ini):
    value = ini.get('fps_limit')
    if value == '0':
        value = ini.get('engine_fps')
    return value if value in TARGETS else '60'

def settings(ini):
    fps = selected(ini)
    return {'fps_limit': fps, 'engine_fps': '60' if fps == '30' else fps, 'vsync': '0'}

def timing(config, applied, regional):
    target = int(config['fps_limit'])
    engine = int(config['engine_fps'])
    if engine > 60 and f'Frame Rate Patch - {engine} FPS' not in applied:
        if regional:
            raise ValueError(f'FPS: requested {target} FPS but the regional {engine} FPS patch was not validated; select 60 FPS or a compatible game revision')
        engine = 60
    # At equal target and validated virtual VBlank, a second independent
    # clock gate in PresentThread can miss ticks. Explicit zero uses VBlank
    # pacing alone, not the legacy display-limited uncapped path.
    limit = 30 if target == 30 else 0
    return engine, {'GOW3_FPS_TARGET': str(target), 'GOW3_ENGINE_FPS': str(engine),
                    'GOW3_FPS_LIMIT': str(limit), 'GOW3_VSYNC': '0'}
