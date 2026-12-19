"""Compile rd-vulkan's ray-tracing and CORTAO shaders into shaders/spirv/rt_shader_data.c.

    python tools/rt_spirv.py [--tree <rd-vulkan dir>]

Compiles shaders/glsl/rt/*.comp (the SHADERS list) with Khronos' glslang (the compiler renderer_spirv.py uses) and
writes one C array per shader for vk_rt*.cpp and vk_cortao.cpp, plus CORTAO's occluder lookup table
(shaders/glsl/rt/cortao/32x32x24x16_R16_UINT.bin, MIT) as rt_cortao_lut. The CORTAO passes (r_ssao 3) target Vulkan
1.0; the ray query passes (r_rt) Vulkan 1.2 (SPIR-V 1.5, which VK_KHR_ray_query needs at 1.4 or later). The engine's
shader_data.c and the scene's scene_shader_data.c are not touched, so r_rt 0 runs exactly the modules it did.
"""
import argparse
import subprocess
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import renderer_spirv as rs  # noqa: E402

ROOT = Path(__file__).resolve().parent.parent
# (file, array, defines, target)
SHADERS = (
    ('cortao_prepass.comp', 'rt_cortao_prepass_comp_spv', (), 'vulkan1.0'),
    ('cortao_main.comp', 'rt_cortao_main_comp_spv', ('-DCORTAO_SAMPLE_COUNT=16',), 'vulkan1.0'),
    ('cortao_main.comp', 'rt_cortao_main8_comp_spv', ('-DCORTAO_SAMPLE_COUNT=8',), 'vulkan1.0'),
    ('cortao_filter.comp', 'rt_cortao_filter_comp_spv', (), 'vulkan1.0'),
    ('rt_debug.comp', 'rt_debug_comp_spv', (), 'vulkan1.2'),
    ('rt_skin.comp', 'rt_skin_comp_spv', (), 'vulkan1.2'),
    ('rt_sun.comp', 'rt_sun_comp_spv', (), 'vulkan1.2'),
    ('rt_sun_temporal.comp', 'rt_sun_temporal_comp_spv', (), 'vulkan1.2'),
    ('rt_sun_filter.comp', 'rt_sun_filter_comp_spv', (), 'vulkan1.2'),
    ('rt_gview.comp', 'rt_gview_comp_spv', (), 'vulkan1.2'),
    ('rt_rrguide.comp', 'rt_rrguide_comp_spv', (), 'vulkan1.2'),
    ('rt_restir_temporal.comp', 'rt_restir_temporal_comp_spv', (), 'vulkan1.2'),
    ('rt_restir_spatial.comp', 'rt_restir_spatial_comp_spv', (), 'vulkan1.2'),
    ('rt_lights_composite.comp', 'rt_lights_composite_comp_spv', (), 'vulkan1.2'),
    ('rt_gi.comp', 'rt_gi_comp_spv', (), 'vulkan1.2'),
    ('rt_gi_resolve.comp', 'rt_gi_resolve_comp_spv', (), 'vulkan1.2'),
    ('rt_gi_filter.comp', 'rt_gi_filter_comp_spv', (), 'vulkan1.2'),
    ('rt_reflect.comp', 'rt_reflect_comp_spv', (), 'vulkan1.2'),
    ('rt_reference.comp', 'rt_reference_comp_spv', (), 'vulkan1.2'),
    # r_rtShade: the full-resolution traced shading (rt_bsdf.glsl / rt_path.glsl, the reference's model), its fallback
    # filters and its composite
    ('rt_shade.comp', 'rt_shade_comp_spv', (), 'vulkan1.2'),
    ('rt_shade.comp', 'rt_shade_refract_comp_spv', ('-DRT_REFRACT',), 'vulkan1.2'),	# r_rtRefract: a map with thick glass
    ('rt_shade.comp', 'rt_shade_paths_comp_spv', ('-DRT_SHADE_PATHS',), 'vulkan1.2'),	# r_rtShadeSparse: the half-size paths pass
    ('rt_shade.comp', 'rt_shade_paths_refract_comp_spv', ('-DRT_SHADE_PATHS', '-DRT_REFRACT'), 'vulkan1.2'),
    ('rt_shade.comp', 'rt_shade_prim_comp_spv', ('-DRT_SHADE_PRIMARY',), 'vulkan1.2'),	# r_rtShadeSparse: the full-size pass
    ('rt_shade.comp', 'rt_shade_prim_refract_comp_spv', ('-DRT_SHADE_PRIMARY', '-DRT_REFRACT'), 'vulkan1.2'),
    ('rt_di_temporal.comp', 'rt_di_temporal_comp_spv', (), 'vulkan1.2'),
    ('rt_di_spatial.comp', 'rt_di_spatial_comp_spv', (), 'vulkan1.2'),
    ('rt_cache_resolve.comp', 'rt_cache_resolve_comp_spv', (), 'vulkan1.2'),
    ('rt_rr_tone.comp', 'rt_rr_tone_comp_spv', (), 'vulkan1.2'),
    ('rt_emis_build.comp', 'rt_emis_build_comp_spv', (), 'vulkan1.2'),
    ('rt_emis_scan.comp', 'rt_emis_scan_comp_spv', (), 'vulkan1.2'),
    ('rt_shade_temporal.comp', 'rt_shade_temporal_comp_spv', (), 'vulkan1.2'),
    ('rt_shade_filter.comp', 'rt_shade_filter_comp_spv', (), 'vulkan1.2'),
    ('rt_shade_composite.comp', 'rt_shade_composite_comp_spv', (), 'vulkan1.2'),
    # r_rtReflect: the render scene's reflections with the ray traced (its RT_TRACE variant; the scene's own blob keeps the
    # marched one)
    ('../scene/scene_ssr.comp', 'scene_ssr_rt_comp_spv', ('--glsl-version', '460', '-DRT_TRACE'), 'vulkan1.2'),
    # r_hairAfterUpscale (vk_hairoverlay.cpp): the characters' hair drawn after DLSS at the output's size with its own 4x
    # MSAA: the pass's depth from the frame's, and the resolved hair over DLSS's output
    ('hair_overlay_depth.vert', 'hair_overlay_depth_vert_spv', (), 'vulkan1.0'),
    ('hair_overlay_depth.frag', 'hair_overlay_depth_frag_spv', (), 'vulkan1.0'),
    ('hair_overlay_composite.comp', 'hair_overlay_composite_comp_spv', (), 'vulkan1.0'),
)
LUT = ('cortao/32x32x24x16_R16_UINT.bin', 'rt_cortao_lut')


def main(argv=None):
    ap = argparse.ArgumentParser()
    ap.add_argument('--tree', default=str(ROOT / 'codemp' / 'rd-vulkan'))
    ap.add_argument('--only', default=None, help='comma-separated array names to compile (others are skipped: a check)')
    a = ap.parse_args(argv)
    tree = Path(a.tree)
    src = tree / 'shaders' / 'glsl' / 'rt'
    if not rs.GLSLANG.exists():
        raise SystemExit('glslang not found at %s (set GLSLANG_EXE)' % rs.GLSLANG)
    only = set(a.only.split(',')) if a.only else None
    parts = ['// Generated by tools/rt_spirv.py from shaders/glsl/rt/: do not edit.\n']
    with tempfile.TemporaryDirectory() as tmp:
        for name, var, defines, target in SHADERS:
            if only and var not in only:
                continue
            out = Path(tmp) / (var + '.spv')
            cmd = [str(rs.GLSLANG), '-S', Path(name).suffix[1:], '-V', '--target-env', target, '-I' + str(src)] + list(defines) + \
                ['-o', str(out), str(src / name)]
            r = subprocess.run(cmd, capture_output=True, text=True)
            if r.returncode != 0:
                print(r.stdout + r.stderr)
                raise SystemExit('%s (%s): glslang exited %d' % (name, var, r.returncode))
            parts.append(rs.c_array(var, out.read_bytes()))
            parts.append('const unsigned int %s_size = sizeof(%s);\n' % (var, var))
    if only:
        print('compiled', len(only), 'shader(s); nothing written')
        return
    lut = (src / LUT[0]).read_bytes()
    parts.append(rs.c_array(LUT[1], lut))
    parts.append('const unsigned int %s_size = sizeof(%s);\n' % (LUT[1], LUT[1]))
    dst = tree / 'shaders' / 'spirv' / 'rt_shader_data.c'
    dst.write_text('\n'.join(parts), encoding='utf-8', newline='\r\n')
    print('wrote', dst)


if __name__ == '__main__':
    main()
