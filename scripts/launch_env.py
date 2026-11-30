#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Shared launch environment for run.py (Windows) and run.sh (Linux).

One source for the graphics options, the selected patches and the direct memory (DMEM) /
VBlank those patches need. The two entry points used to duplicate this and drifted apart: the
Linux run.sh missed the GoW3 graphics defaults and the DMEM, so textures were corrupted and the
game faulted building its heaps.
"""
import os
import sys
from pathlib import Path

PORT = Path(__file__).resolve().parent.parent


def disable_shadows_requested(ini):
    """New positive-toggle setting wins; legacy inverse toggle remains readable."""
    if 'disable_dynamic_shadows' in ini:
        return ini['disable_dynamic_shadows'] == '1'
    return ini.get('effect_dynamic_shadows', '1') == '0'


def derive(game, config, state_path, env, regional_out=None, patches_dir=None, patches_config=None):
    """Plan one launch.

    game:       the game folder (eboot.bin)
    config:     gow3.ini path
    state_path: graphics_state.json path (restart confirmation)
    env:        the current environment (GOW3_PATCHES, GOW3_PATCHES_ONLY, explicit overrides)

    Returns:
      updates:     environment variables the graphics options become (GOW3_DEFERRED_READBACK,
                   GOW3_STALE_READBACK, GOW3_ASYNC_SHADERS, GOW3_UPSCALER, GOW3_READBACK_LINEAR)
      patch_names: the selected patch names, resolution and frame rate included
      dmem, vblank: MiB / Hz the selected patches need, or None
      reverted:    a restart never reached the game; the last good options were restored
    """
    sys.path.insert(0, str(PORT / 'scripts'))
    import graphics_options
    from patches import game_profile, game_title_id, patch_profile_status, patch_requirements, selected_patches

    # Upgrade previous duplicated pixel-size entries before preparing the launch
    # state, so both launchers and the persisted ini agree on one canonical name.
    old_ini = graphics_options.read_ini(config)
    compile_only = env.get('GOW3_AOT_COMPILE_ONLY') == '1'
    previous = old_ini.get('render_resolution')
    if not compile_only and previous is not None:
        canonical = graphics_options.canonical_resolution(previous)
        if canonical != previous:
            graphics_options.write_keys(config, {'render_resolution': canonical})
    if compile_only:
        # Preview the same rollback that gameplay would select, without
        # consuming the restart attempt or modifying the player's settings.
        graphics, reverted = graphics_options.startup_options(old_ini), False
        if old_ini.get('restart_unconfirmed') == '1':
            import json
            try:
                state = json.loads(Path(state_path).read_text(encoding='utf-8'))
                if state.get('attempt') and state.get('last_good'):
                    graphics = graphics_options.startup_options(state['last_good'])
                    reverted = True
            except (OSError, ValueError, AttributeError, TypeError):
                pass
    else:
        graphics, reverted = graphics_options.prepare(config, state_path)
    android_port = env.get('GOW3_ANDROID_PORT') == '1'
    unified_fps = android_port and bool(env.get('GOW3_BIONIC_RUNNER'))
    if unified_fps:
        import android_fps
        fps_config = android_fps.settings(old_ini)
        graphics['engine_fps'] = fps_config['engine_fps']
        if not compile_only:
            graphics_options.write_keys(config, fps_config)
    ini = graphics_options.read_ini(config)
    # Earlier Android builds wrote no frames_queued key and silently used one
    # in-flight frame, forcing the CPU submission thread to wait for the GPU
    # once each frame. Use two only when that key is absent; explicit 1/2/0
    # choices remain untouched. The in-game setting still controls latency.
    if android_port and not compile_only and 'frames_queued' not in ini:
        graphics_options.write_keys(config, {'frames_queued': '2'})
        ini = graphics_options.read_ini(config)
    # Bionic opt-in Snapdragon GSR2: unlike the broken old FSR3 Android route,
    # it is an upstream Qualcomm provider. All other upscalers stay disabled.
    # Native AA is GSR2 running with equal input/output dimensions, not GSR2 Off.
    # Preserve the user's provider at every preset, including preset=0.
    # The GPU dispatch path determines whether the scene requires enlargement.
    # GSR2 is kept in the runtime for future work, but 8K is not a GSR2
    # target. The 8K eboot patch must never silently become its 720p fallback.
    # Spatial-only filter is independent of game resolution. Keep the user's
    # original 240p...8K patch selection; never force the old 720p output.
    gsr2_requested = android_port and ini.get('upscaler') == 'gsr2'
    if android_port and not compile_only and ini.get('upscaler') not in ('off', 'gsr2'):
        graphics_options.write_keys(config, {'upscaler': 'off', 'preset': '0',
                                             'fsr1': '0', 'rcas': '0'})
        ini = graphics_options.read_ini(config)
    updates = dict(graphics_options.environment(graphics))
    if android_port and env.get('GOW3_BIONIC_RUNNER'):
        try:
            physical_mib = int(env.get('GOW3_DEVICE_MEM_MB', '0'))
        except ValueError:
            physical_mib = 0
        # An 8 GiB phone reports less than its nominal RAM after hardware reservations.
        if 7 * 1024 <= physical_mib <= 9 * 1024:
            updates['GOW3_ANDROID_8GB_MEMORY'] = '1'
    if android_port:
        updates['GOW3_UPSCALER'] = 'gsr2' if gsr2_requested else 'none'
        updates['GOW3_FSR1'] = '0'
        updates['GOW3_RCAS'] = '0'
        updates['GOW3_UPSCALER_SOURCE'] = ('gsr2-spatial-1to1' if gsr2_requested
            else 'disabled-android')
        if gsr2_requested:
            updates['GOW3_GSR2_SPATIAL_ONLY'] = '1'
            updates['GOW3_GSR2_DIRECT_VIDEOOUT'] = '1'
            updates['GOW3_GSR2_PREHUD_COMPOSITE'] = '0'
        updates['GOW3_RESOLUTION_STATUS'] = 'native-game-patch'
    elif 'GOW3_UPSCALER' not in env:
        updates['GOW3_UPSCALER'] = 'none'
        updates['GOW3_UPSCALER_SOURCE'] = 'desktop-safe-default'
    if 'GOW3_READBACK_LINEAR' not in env:
        updates['GOW3_READBACK_LINEAR'] = '1'
    updates['GOW3_READBACK_LINEAR_SOURCE'] = (
        'override' if 'GOW3_READBACK_LINEAR' in env else 'android-safe-default')
    identity_check = patch_profile_status(game)
    from patches import (CUSA01715_0102_ANDROID_SHA, REFERENCE_SHA256,
                         game_profile_for, generate_regional_patches)
    regional = android_port and regional_out is not None
    regional_profile = game_profile_for(game) if regional else None
    discover = bool(regional_profile and identity_check['eboot_sha256'])
    if regional and discover:
        identity_check = dict(identity_check, supported=True, reason='signature-discovery',
            eboot_matches=identity_check['eboot_sha256'] in (REFERENCE_SHA256,CUSA01715_0102_ANDROID_SHA),
            patch_sites_match=None)
    # No preset-to-resolution remapping. GSR2 spatial samples the real
    # resolved guest VideoOut one-to-one at the user-selected resolution.
    # This preserves original game's resolution and the existing 8K validation.
    resolution = graphics['render_resolution']
    if android_port and resolution in graphics_options.DIRECT_RESOLUTIONS:
        if discover or (identity_check['title_id'] in ('CUSA01623', 'CUSA01715') and
            identity_check['reason'] == 'validated' and
            (identity_check['app_version'], identity_check['eboot_sha256']) in (
                ('01.00', REFERENCE_SHA256), ('01.02', CUSA01715_0102_ANDROID_SHA))):
            updates['GOW3_PATCH_INPUT_RES'] = graphics_options.DIRECT_PIXEL_RESOLUTIONS[resolution]
            updates['GOW3_RESOLUTION_STATUS'] = 'verified-direct-game-patch'
        else:
            graphics['render_resolution'] = 'native'
            updates['GOW3_RESOLUTION_STATUS'] = 'unsupported-eboot-native-fallback'

    names, dmem, vblank = [], None, None
    shadow_requested = disable_shadows_requested(ini)
    updates['GOW3_SHADOWS_REQUESTED'] = 'off' if shadow_requested else 'on'
    updates['GOW3_SHADOWS_STATUS'] = 'pending' if shadow_requested else 'enabled'
    identity = identity_check
    profile = regional_profile if regional else game_profile(identity['title_id'])
    reason = identity['reason'] or 'unknown'
    if identity['reason'] != 'validated':
        # An unknown Android build must never inherit desktop patch names through an env override.
        if profile is None or identity['eboot_matches'] is False:
            updates['GOW3_PATCH_STATUS'] = identity['reason']
    if profile and identity['reason'] in ('validated','signature-discovery'):
        try:
            names = selected_patches(profile[1], profile[2], env.get('GOW3_PATCHES', ''),
                                     env.get('GOW3_PATCHES_ONLY') == '1',
                                     startup_black_screen=graphics['patch_startup_black_screen'] != '0')
        except ValueError:
            # Two resolution patches (or another exclusivity violation) cannot both apply.
            names, reason = [], 'patch-conflict'
        if reason in ('validated','signature-discovery'):
            # gow3.ini decides the resolution and frame rate patches (in-game menu, launcher).
            names = graphics_options.patch_names(names, graphics)
            # Restrict the shadow-job branch patch to the verified executables.
            shadow_patch = 'Disable Dynamic Shadows'
            names = [name for name in names if name != shadow_patch]
            if shadow_requested and (discover or identity['eboot_sha256'] in (
                    REFERENCE_SHA256, CUSA01715_0102_ANDROID_SHA)):
                names.append(shadow_patch)
            updates['GOW3_SHADOWS_STATUS'] = ('disabled-patch-selected'
                if shadow_patch in names else
                'unsupported-eboot' if shadow_requested else 'enabled')
            if android_port:
                # Only explicit Android toggles affect their own named patches.
                # Keep mandatory fixes and Home resolution/FPS selection intact.
                optional = {
                    'skip_intro': 'Skip Intro',
                    'patch_skip_video': 'Skip Any Video With X Button',
                    'patch_disable_ssao': 'Disable SSAO',
                    'patch_disable_motion_blur': 'Disable Motion Blur',
                    'patch_disable_dof': 'Disable Depth of Field',
                    'patch_disable_bloom': 'Disable Bloom',
                    'patch_disable_soft_particles': 'Disable Soft Particles',
                    'patch_msaa_1x': 'Disable MSAA (1x)',
                }
                for key, patch in optional.items():
                    if key not in ini:
                        continue
                    if ini[key] == '1' and patch not in names:
                        names.append(patch)
                    elif ini[key] != '1':
                        names = [name for name in names if name != patch]
            expand_arena = graphics['expand_video_arena'] != '0'
            dmem, vblank = patch_requirements(profile[1], names, profile[2],
                                              expand_video_arena=expand_arena)
            if not expand_arena:
                from patches import DMEM_RETAIL_MB
                dmem = max(dmem or 0, DMEM_RETAIL_MB)
            # The retail pool plus the patches' extra DMEM must fit the device (design: gate
            # values by device/runtime capability and fail with a clear log, not an OOM kill).
            device_mem = env.get('GOW3_DEVICE_MEM_MB')
            if not regional and dmem and device_mem and str(device_mem).isdigit() and dmem > int(device_mem):
                names, dmem, vblank, reason = [], None, None, 'insufficient-memory-budget'
    if android_port:
        # Renderer quality controls are independent of guest code patches.
        # Retired: ignore an enabled value in an older installation's INI.
        updates['GOW3_UB2_EFFECT_VRS']='0'
        updates['GOW3_UB2_TEXTURE_LOD']='1' if ini.get('ub2_texture_lod')=='1' else '0'
    if regional:
        physical=env.get('GOW3_DEVICE_MEM_MB','')
        report=generate_regional_patches(game,regional_out,names,
            updates.get('GOW3_PATCH_INPUT_RES',''),graphics['expand_video_arena']!='0',
            int(physical) if str(physical).isdigit() else None,patches_dir,patches_config)
        names=report['applied']
        # The validated branch is not proof that every game pass is single-sample.
        updates['GOW3_MSAA_PATCH_STATUS']=('scene-branch-applied' if
            'Disable MSAA (1x)' in names or 'Resolution Patch - 8K' in names else
            'unresolved-signature' if ini.get('patch_msaa_1x')=='1' else 'off')
        dmem,vblank=report['dmem_mb'],report['vblank_hz']
        if discover and reason!='patch-conflict':
            reason=('partial-signature-discovery' if report['skipped'] and names else
                    'unresolved-signatures' if report['skipped'] else 'validated')
        identity=dict(identity,patch_sites_match=bool(discover and not report['skipped']),reason=reason)
        if report['android_native_resolution']:
            updates['GOW3_PATCH_INPUT_RES']=report['android_native_resolution']['render']
            updates['GOW3_RESOLUTION_STATUS']='verified-direct-game-patch'
        else:
            updates.pop('GOW3_PATCH_INPUT_RES',None)
            updates['GOW3_RESOLUTION_STATUS']=('native-game-patch' if
                any(n.startswith('Resolution Patch') for n in names) else
                'unresolved-native-fallback' if resolution!='native' else 'native')
        updates['GOW3_SHADOWS_STATUS']=('disabled-patch-validated' if 'Disable Dynamic Shadows' in names
            else 'unresolved-signature' if shadow_requested else 'enabled')
    if not regional and reason != 'validated' and updates.pop('GOW3_PATCH_INPUT_RES', None):
        updates['GOW3_RESOLUTION_STATUS'] = 'unsupported-eboot-native-fallback'
    if unified_fps:
        vblank, fps_env = android_fps.timing(fps_config, names, regional)
        updates.update(fps_env)
    updates.update({'GOW3_GAME_TITLE': identity['title_id'] or 'unknown',
                    'GOW3_GAME_VERSION': identity['app_version'] or 'unknown',
                    'GOW3_EBOOT_SHA256': identity['eboot_sha256'] or 'unavailable',
                    'GOW3_PATCH_STATUS': reason})
    return {'updates': updates, 'patch_names': names, 'dmem': dmem, 'vblank': vblank,
            'reverted': reverted, 'identity': identity}


def _quote(value):
    return "'" + value.replace("'", "'\\''") + "'"


def main(argv):
    import argparse
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--game', required=True, type=Path)
    p.add_argument('--config', required=True, type=Path)
    p.add_argument('--state', required=True, type=Path)
    p.add_argument('--shell', action='store_true',
                   help='print export KEY=VALUE lines (for run.sh) instead of JSON')
    p.add_argument('--regional-out',type=Path,help='resolve and write patches for this prepared Android image')
    p.add_argument('--patches-dir',type=Path)
    p.add_argument('--patches-config',type=Path)
    a = p.parse_args(argv)
    plan = derive(a.game, a.config, a.state, dict(os.environ),a.regional_out,a.patches_dir,a.patches_config)
    if not a.shell:
        import json
        print(json.dumps(plan))
        return 0
    exports = dict(plan['updates'])
    if a.regional_out is not None or plan['patch_names'] or plan['updates'].get('GOW3_PATCH_STATUS') == 'validated':
        exports['GOW3_PATCHES'] = ';'.join(plan['patch_names'])
        exports['GOW3_PATCHES_ONLY'] = '1'
    if plan['dmem']:
        exports['GOW3_DMEM_MB'] = str(plan['dmem'])
    if plan['vblank']:
        exports['GOW3_VBLANK_HZ'] = str(plan['vblank'])
    for key, value in exports.items():
        print(f'export {key}={_quote(str(value))}')
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
