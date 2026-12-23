"""build_shaders: compiles the native view's shaders into a C header.

  python tools/shaders/build_shaders.py [--spirv-only] [present.hlsl ...]

Compiles src/Render/shaders/mesh.hlsl (and the shade*.hlsli and spot*.hlsli it
includes), post.hlsl (and the post*.hlsli it includes), velocity.hlsl,
gamma.hlsl, mips.hlsl, enhance.hlsl and fsr.hlsl twice each: DXBC (fxc, shader model 5.1) for SDL_gpu's Direct3D 12 backend and SPIR-V
(dxc) for its Vulkan backend, checks the SPIR-V (spirv-val, and spirv-cross
--reflect for the descriptor sets SDL_gpu expects), and writes
src/Render/shaders/mesh_shaders.gen.h, post_shaders.gen.h and the others'
<name>_shaders.gen.h with the bytes, so building band3 needs none of these tools.
present.hlsl, the native renderer's picture drawn on the SDK presenter's own
Direct3D 12 command list, is DXBC alone, into present_shaders.gen.h.
Run it after changing a shader and check in the headers; name shader files to
compile those alone and leave the other headers as they are. --spirv-only, where
there's no fxc (Linux), compiles the SPIR-V alone and keeps each header's DXBC
as it is: only for a change Direct3D 12 can do without (the DXBC still works
with the C++ as changed), and the headers still need a full run on Windows. A
header or stage that has no DXBC yet gets a placeholder that isn't DXBC, which
gpu_view.cpp leaves undrawn on Direct3D 12.

Finds fxc in the Windows 10 SDK and dxc, spirv-val and spirv-cross in the Vulkan
SDK (VULKAN_SDK, or C:/VulkanSDK/<newest>); FXC, DXC, SPIRV_VAL and SPIRV_CROSS
override them. Standard library only.
"""

import glob
import json
import os
import shutil
import subprocess
import sys
import tempfile

REPO = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
SHADER_DIR = os.path.join(REPO, "src", "Render", "shaders")
# Each shader file: its header, and its stages as (array name stem, entry
# point, fxc profile, dxc profile, what spirv-cross --reflect must report).
# SDL_gpu's sets are 0 vertex resources, 1 vertex uniforms, 2 pixel resources,
# 3 pixel uniforms.
# PSMain's variants, each PSMain compiled with flags.x's `mask` bits fixed to
# `bits` (shade_params.hlsli's kShade*) and, with `hw`, the shader's own
# filtering left out (every filtered map kSampleHardware's). gpu_view.cpp draws
# with the first that fits a draw (kMeshVariantDefs), else the general PSMain.
# The last is which draws may use it, as (RB3's blends, depth tested, depth
# written): each variant's pipelines are all made at boot, at about 50 KB each, so
# only for draws it helps.
ANY = (0xfe, False, False)  # all but Dest, which writes no colour
TESTED = (0x1e, True, False)  # Src, Add, SrcAlpha and SrcAlphaAdd
OPAQUE = (0x02, True, True)  # Src
FADED = (0x1c, False, False)  # Add, SrcAlpha and SrcAlphaAdd
FADED_TESTED = (0x1c, True, False)
MESH_VARIANTS = [
    # Without the alpha cut (0x20000), so without a discard: the GPU can then
    # test depth before it shades, and shade nothing hidden. The first five as
    # the ones with it, below
    (0x77df8019, 0x00080009, True, TESTED),
    (0x77d78019, 0x00000001, True, TESTED),
    (0x78dff819, 0x00000009, True, TESTED),
    (0x78df8019, 0x00000009, True, TESTED),
    (0x77d60019, 0x00000001, True, FADED_TESTED),
    # lit per pixel as the third, and a projected light that multiplies: the
    # stage floor with the band's shadow on it
    (0x789ff819, 0x00000009, True, OPAQUE),
    # everything PSMain does
    (0x40020000, 0x00000000, False, OPAQUE),
    # With the alpha cut, or not depth tested:
    # lit per vertex (the crowd's impostors among them): no normal maps, no
    # projected light, shadow, refraction, movie, box map, fades
    (0x77dd8019, 0x00080009, True, ANY),
    # unlit, likewise
    (0x77d58019, 0x00000001, True, ANY),
    # lit per pixel, without those or the skin and hair families, rim light and
    # billboards, the character's self-shadow as it is. (Shadow fixed off too
    # made 40 VGPRs rather than 48, but fxc then reorders the light colour's
    # products: 1-2 levels off in a few pixels a frame.)
    (0x78ddf819, 0x00000009, True, ANY),
    # lit per pixel with the families, rim light and shadow as they are
    (0x78dd8019, 0x00000009, True, ANY),
    # unlit, with the fades: the track's gems, lanes and beat lines
    (0x77d40019, 0x00000001, True, FADED),
]
# PSSoftParticle's one variant, as PSMain's: unlit without the alpha cut, the
# game's smoke (mask, bits); every filtered map the device's sampler's
SOFT_VARIANT = (0x77d78019, 0x00000001)
MESH_PIXEL_BINDINGS = {("ubos", "PixelUniforms", 3, 0), ("textures", "tex", 2, 0),
                       ("textures", "spec_tex", 2, 1), ("textures", "glow_tex", 2, 2),
                       ("textures", "proj_tex", 2, 3), ("textures", "gobo_tex", 2, 4),
                       ("textures", "behind_tex", 2, 5), ("textures", "shadow_tex", 2, 6),
                       ("textures", "normal_tex", 2, 7), ("textures", "detail_tex", 2, 8)}


def mesh_variant_stages():
    stages = []
    for n, (mask, bits, hw, _) in enumerate(MESH_VARIANTS):
        defines = [f"SHADE_FIXED_MASK={mask}", f"SHADE_FIXED_BITS={bits}"]
        if hw:
            defines.append("SHADE_HW_FILTER=1")
        # a variant may leave maps out: its bindings are some of PSMain's
        stages.append((f"kMeshPixelVariant{n}", "PSMain", "ps_5_1", "ps_6_0",
                       MESH_PIXEL_BINDINGS, defines))
    return stages


SHADERS = [
    ("mesh.hlsl", "mesh_shaders.gen.h", [
        ("kMeshVertex", "VSMain", "vs_5_1", "vs_6_0",
         {("ubos", "VertexUniforms", 1, 0), ("ssbos", "bones", 0, 0)}),
        ("kMeshPixel", "PSMain", "ps_5_1", "ps_6_0", MESH_PIXEL_BINDINGS),
        ("kSpotPixel", "PSSpotCone", "ps_5_1", "ps_6_0",
         {("ubos", "PixelUniforms", 3, 0), ("ubos", "SpotUniforms", 3, 1),
          ("textures", "tex", 2, 0), ("textures", "scene_depth_tex", 2, 9),
          ("textures", "density_tex", 2, 10)}),
        ("kSoftPixel", "PSSoftParticle", "ps_5_1", "ps_6_0",
         {("ubos", "PixelUniforms", 3, 0), ("ubos", "SpotUniforms", 3, 1),
          ("textures", "tex", 2, 0), ("textures", "spec_tex", 2, 1),
          ("textures", "glow_tex", 2, 2), ("textures", "proj_tex", 2, 3),
          ("textures", "gobo_tex", 2, 4), ("textures", "behind_tex", 2, 5),
          ("textures", "shadow_tex", 2, 6), ("textures", "normal_tex", 2, 7),
          ("textures", "detail_tex", 2, 8), ("textures", "scene_depth_tex", 2, 9)}),
        ("kSoftPixelUnlit", "PSSoftParticle", "ps_5_1", "ps_6_0",
         MESH_PIXEL_BINDINGS | {("ubos", "SpotUniforms", 3, 1),
                                ("textures", "scene_depth_tex", 2, 9)},
         [f"SHADE_FIXED_MASK={SOFT_VARIANT[0]}", f"SHADE_FIXED_BITS={SOFT_VARIANT[1]}",
          "SHADE_HW_FILTER=1"]),
        # a shadow map's depth: no resources
        ("kShadowDepthPixel", "PSShadowDepth", "ps_5_1", "ps_6_0", set()),
    ] + mesh_variant_stages()),
    ("post.hlsl", "post_shaders.gen.h", [
        ("kFullscreenVertex", "VSFullscreen", "vs_5_1", "vs_6_0", set()),
        ("kResolvePixel", "PSResolve", "ps_5_1", "ps_6_0",
         {("ubos", "PostUniforms", 3, 0), ("textures", "color_tex", 2, 0),
          ("textures", "depth_tex", 2, 1)}),
        ("kOverlayStartPixel", "PSOverlayStart", "ps_5_1", "ps_6_0",
         {("ubos", "PostUniforms", 3, 0), ("textures", "color_tex", 2, 0),
          ("textures", "depth_tex", 2, 1)}),
        ("kDownsamplePixel", "PSDownsample", "ps_5_1", "ps_6_0",
         {("ubos", "PostUniforms", 3, 0), ("textures", "color_tex", 2, 0)}),
        ("kBlurPixel", "PSBlur", "ps_5_1", "ps_6_0",
         {("ubos", "PostUniforms", 3, 0), ("textures", "color_tex", 2, 0)}),
        ("kGlarePixel", "PSGlare", "ps_5_1", "ps_6_0",
         {("ubos", "PostUniforms", 3, 0), ("textures", "color_tex", 2, 0)}),
        ("kCompositePixel", "PSComposite", "ps_5_1", "ps_6_0",
         {("ubos", "PostUniforms", 3, 0), ("textures", "color_tex", 2, 0),
          ("textures", "depth_tex", 2, 1), ("textures", "dof_tex", 2, 2),
          ("textures", "bloom0_tex", 2, 3), ("textures", "bloom1_tex", 2, 4),
          ("textures", "bloom2_tex", 2, 5), ("textures", "volume_tex", 2, 6),
          ("textures", "density_tex", 2, 7), ("textures", "soft_tex", 2, 8),
          ("textures", "noise_tex", 2, 9), ("textures", "velocity_tex", 2, 10)}),
        ("kCompositeHistoryPixel", "PSCompositeHistory", "ps_5_1", "ps_6_0",
         {("ubos", "PostUniforms", 3, 0), ("textures", "color_tex", 2, 0),
          ("textures", "depth_tex", 2, 1), ("textures", "dof_tex", 2, 2),
          ("textures", "bloom0_tex", 2, 3), ("textures", "bloom1_tex", 2, 4),
          ("textures", "bloom2_tex", 2, 5), ("textures", "volume_tex", 2, 6),
          ("textures", "density_tex", 2, 7), ("textures", "soft_tex", 2, 8),
          ("textures", "noise_tex", 2, 9), ("textures", "velocity_tex", 2, 10),
          ("textures", "prev_tex", 2, 11)}),
        # the velocity pass: the scene's depth alone (t1; t0 bound, not read)
        ("kVelocityPixel", "PSVelocity", "ps_5_1", "ps_6_0",
         {("ubos", "PostUniforms", 3, 0), ("textures", "depth_tex", 2, 1)}),
    ]),
    # the camera motion blur's object pass: meshes into the velocity texture
    ("velocity.hlsl", "velocity_shaders.gen.h", [
        ("kVelocityObjectVertex", "VSVelocityObject", "vs_5_1", "vs_6_0",
         {("ubos", "ObjectVertexUniforms", 1, 0), ("ssbos", "bones", 0, 0)}),
        ("kVelocityObjectPixel", "PSVelocityObject", "ps_5_1", "ps_6_0",
         {("ubos", "ObjectPixelUniforms", 3, 0), ("textures", "depth_tex", 2, 0)}),
    ]),
    # the display gamma ramp's pass, drawn with post.hlsl's VSFullscreen
    ("gamma.hlsl", "gamma_shaders.gen.h", [
        ("kGammaPixel", "PSGamma", "ps_5_1", "ps_6_0",
         {("ubos", "GammaUniforms", 3, 0), ("textures", "color_tex", 2, 0)}),
        ("kGammaAlphaPixel", "PSGammaAlpha", "ps_5_1", "ps_6_0",
         {("ubos", "GammaUniforms", 3, 0), ("textures", "color_tex", 2, 0)}),
    ]),
    # the CRT output's picture, scaled into the CRT's 720 x 480, drawn with
    # post.hlsl's VSFullscreen
    ("crt.hlsl", "crt_shaders.gen.h", [
        ("kCrtScalePixel", "PSCrtScale", "ps_5_1", "ps_6_0",
         {("ubos", "CrtUniforms", 3, 0), ("textures", "color_tex", 2, 0)}),
    ]),
    # band3's own picture enhancements (gpu_view.cpp draws them only once this
    # header exists), drawn with post.hlsl's VSFullscreen
    ("enhance.hlsl", "enhance_shaders.gen.h", [
        ("kFxaaPixel", "PSFxaa", "ps_5_1", "ps_6_0",
         {("ubos", "EnhanceUniforms", 3, 0), ("textures", "color_tex", 2, 0)}),
        # the lens flares' tests: the world's depth in t0
        ("kFlareTestPixel", "PSFlareTest", "ps_5_1", "ps_6_0",
         {("ubos", "EnhanceUniforms", 3, 0), ("textures", "color_tex", 2, 0)}),
    ]),
    # native_fsr's FSR 1 passes (EASU, then RCAS) scaling a native_max_height
    # picture up to the window, drawn with post.hlsl's VSFullscreen
    # (gpu_view.cpp draws them only where the header has the backend's bytes)
    ("fsr.hlsl", "fsr_shaders.gen.h", [
        ("kFsrEasuPixel", "PSFsrEasu", "ps_5_1", "ps_6_0",
         {("ubos", "FsrUniforms", 3, 0), ("textures", "color_tex", 2, 0)}),
        ("kFsrRcasPixel", "PSFsrRcas", "ps_5_1", "ps_6_0",
         {("ubos", "FsrUniforms", 3, 0), ("textures", "color_tex", 2, 0)}),
    ]),
    # a texture pass's mips, each level from the one above as SDL's blits
    # make them
    ("mips.hlsl", "mips_shaders.gen.h", [
        ("kMipVertex", "VSMip", "vs_5_1", "vs_6_0", set()),
        ("kMipPixel", "PSMip", "ps_5_1", "ps_6_0",
         {("ubos", "MipUniforms", 3, 0), ("textures", "source_tex", 2, 0)}),
    ]),
    # the native renderer's picture on the window, on the SDK presenter's
    # Direct3D 12 command list: DXBC alone (no dxc profile), with the root
    # signature native_view.cpp makes rather than SDL_gpu's layout
    ("present.hlsl", "present_shaders.gen.h", [
        ("kPresentVertex", "VSPresent", "vs_5_1", None, None),
        ("kPresentPixel", "PSPresent", "ps_5_1", None, None),
        # VR's eyes into a typed sRGB swapchain (xr_present.cpp)
        ("kPresentPixelLinear", "PSPresentLinear", "ps_5_1", None, None),
        # VR's HUD panel into its quad layer's image, alpha kept
        ("kPresentPixelHud", "PSPresentHud", "ps_5_1", None, None),
        ("kPresentPixelHudLinear", "PSPresentHudLinear", "ps_5_1", None, None),
    ]),
]


# dxc's arguments for a shader file beyond the usual: AMD's FidelityFX headers
# (ffx/) are HLSL 2018, with ternaries on vectors that HLSL 2021 (dxc's
# default) refuses. fxc takes them as they are.
DXC_EXTRA = {
    "fsr.hlsl": ["-HV", "2018"],
}


def find_tool(env, names, patterns):
    if os.environ.get(env):
        return os.environ[env]
    for name in names:
        found = shutil.which(name)
        if found:
            return found
    for pattern in patterns:
        # the newest SDK first
        matches = sorted(glob.glob(pattern), reverse=True)
        if matches:
            return matches[0]
    sys.exit(f"build_shaders: can't find {names[0]}; set {env}")


def vulkan_sdk_bins():
    bins = []
    if os.environ.get("VULKAN_SDK"):
        bins.append(os.path.join(os.environ["VULKAN_SDK"], "Bin"))
        bins.append(os.path.join(os.environ["VULKAN_SDK"], "bin"))
    bins += sorted(glob.glob("C:/VulkanSDK/*/Bin"), reverse=True)
    return bins


def run(command):
    result = subprocess.run(command, capture_output=True, text=True)
    if result.returncode != 0:
        sys.exit(f"build_shaders: {' '.join(command)} failed:\n{result.stdout}{result.stderr}")
    return result.stdout


def check_reflection(entry, expected, reflect_json, subset=False):
    data = json.loads(reflect_json)
    found = set()
    for kind in ("ubos", "ssbos", "textures", "separate_images", "separate_samplers"):
        for item in data.get(kind, []):
            # dxc names a cbuffer's block type.<name>
            name = item["name"].removeprefix("type.")
            found.add((kind, name, item.get("set"), item.get("binding")))
    if found != expected and not (subset and found <= expected):
        sys.exit(f"build_shaders: {entry}'s SPIR-V bindings are {sorted(found)}, "
                 f"SDL_gpu wants {sorted(expected)}")


def c_array(name, data):
    if not data:
        # --spirv-only's for a stage with no DXBC yet: one zero byte, which
        # isn't DXBC (gpu_view.cpp checks for its "DXBC" magic)
        return "\n".join([f"// no DXBC yet (build_shaders.py --spirv-only): rerun on Windows",
                          f"inline constexpr unsigned char {name}[1] = {{0x00}};"])
    lines = [f"inline constexpr unsigned char {name}[{len(data)}] = {{"]
    for i in range(0, len(data), 16):
        lines.append("    " + ", ".join(f"0x{b:02x}" for b in data[i:i + 16]) + ",")
    lines.append("};")
    return "\n".join(lines)


def kept_dxbc(header_path, stem):
    # the DXBC array `stem`Dxbc already in the header, for --spirv-only; none
    # (b"") for a header or stage that has none yet, which c_array writes as a
    # placeholder that isn't DXBC
    import re
    if not os.path.exists(header_path):
        print(f"build_shaders: no {os.path.basename(header_path)} yet: {stem} has no DXBC "
              f"until a run with fxc")
        return b""
    with open(header_path) as f:
        text = f.read()
    m = re.search(r"inline constexpr unsigned char " + stem + r"Dxbc\[\d+\] = \{(.*?)\};",
                  text, re.S)
    if not m:
        print(f"build_shaders: {os.path.basename(header_path)} has no {stem}Dxbc: it has none "
              f"until a run with fxc")
        return b""
    data = bytes(int(b, 16) for b in re.findall(r"0x([0-9a-f]{2})", m.group(1)))
    # the placeholder of an earlier --spirv-only run
    return data if data[:4] == b"DXBC" else b""


def main():
    exe = ".exe" if os.name == "nt" else ""
    args = sys.argv[1:]
    spirv_only = "--spirv-only" in args
    args = [a for a in args if a != "--spirv-only"]
    fxc = None if spirv_only else find_tool("FXC", ["fxc"], [
        "C:/Program Files (x86)/Windows Kits/10/bin/10.*/x64/fxc.exe"])
    sdk = vulkan_sdk_bins()
    dxc = find_tool("DXC", ["dxc"], [os.path.join(b, "dxc" + exe) for b in sdk])
    spirv_val = find_tool("SPIRV_VAL", ["spirv-val"],
                          [os.path.join(b, "spirv-val" + exe) for b in sdk])
    spirv_cross = find_tool("SPIRV_CROSS", ["spirv-cross"],
                            [os.path.join(b, "spirv-cross" + exe) for b in sdk])

    only = set(args)
    unknown = only - {source_name for source_name, _, _ in SHADERS}
    if unknown:
        sys.exit(f"build_shaders: no shader file {', '.join(sorted(unknown))}")
    for source_name, header_name, stages in SHADERS:
        if only and source_name not in only:
            continue
        if spirv_only and all(stage[3] is None for stage in stages):
            continue
        source = os.path.join(SHADER_DIR, source_name)
        header_path = os.path.join(SHADER_DIR, header_name)
        arrays = []
        with tempfile.TemporaryDirectory() as tmp:
            for stem, entry, fxc_profile, dxc_profile, expected, *rest in stages:
                defines = rest[0] if rest else []
                dxbc = os.path.join(tmp, entry + ".dxbc")
                if spirv_only:
                    with open(dxbc, "wb") as f:
                        f.write(kept_dxbc(header_path, stem))
                else:
                    run([fxc, "/nologo", "/O3", "/Qstrip_debug", "/Qstrip_reflect",
                         "/T", fxc_profile, "/E", entry, "/Fo", dxbc]
                        + [a for d in defines for a in ("/D", d)] + [source])
                with open(dxbc, "rb") as f:
                    arrays.append(c_array(stem + "Dxbc", f.read()))
                if dxc_profile is None:
                    print(f"{entry}: {os.path.getsize(dxbc)} bytes DXBC")
                    continue
                spirv = os.path.join(tmp, entry + ".spv")
                # Vulkan 1.0 (SPIR-V 1.0): SDL_gpu creates its Vulkan instance
                # at API 1.0, which allows no newer SPIR-V
                run([dxc, "-spirv", "-fspv-target-env=vulkan1.0", "-O3",
                     "-T", dxc_profile, "-E", entry, "-Fo", spirv]
                    + DXC_EXTRA.get(source_name, [])
                    + ["-D" + d for d in defines] + [source])
                run([spirv_val, "--target-env", "vulkan1.0", spirv])
                check_reflection(stem, expected, run([spirv_cross, spirv, "--reflect"]),
                                 subset=bool(defines))
                with open(spirv, "rb") as f:
                    arrays.append(c_array(stem + "Spirv", f.read()))
                print(f"{stem}: {os.path.getsize(dxbc)} bytes DXBC, "
                      f"{os.path.getsize(spirv)} bytes SPIR-V")

        entries = " and ".join(dict.fromkeys(stage[1] for stage in stages))
        if all(stage[3] is None for stage in stages):
            what = ["// DXBC (shader model 5.1) for the SDK presenter's Direct3D 12 command list.",
                    f"// Entry points {entries}."]
        else:
            what = ["// DXBC (shader model 5.1) for SDL_gpu's Direct3D 12 backend, SPIR-V for its",
                    f"// Vulkan backend. Entry points {entries}."]
        if source_name == "mesh.hlsl":
            # gpu_view.cpp's kMeshVariantDefs: mask, bits, hw, blends, tested,
            # written, in MESH_VARIANTS' order
            arrays.append("\n".join(
                ["// kSoftPixelUnlit's fixed flags.x bits (build_shaders.py's SOFT_VARIANT)",
                 f"inline constexpr unsigned kSoftVariantMask = {SOFT_VARIANT[0]}u;",
                 f"inline constexpr unsigned kSoftVariantBits = {SOFT_VARIANT[1]}u;"]))
            def b(value):
                return "true" if value else "false"
            rows = [f"    {{{mask}u, {bits}u, {b(hw)}, {blends}u, {b(tested)}, {b(written)}, "
                    f"kMeshPixelVariant{i}Dxbc, sizeof(kMeshPixelVariant{i}Dxbc), "
                    f"kMeshPixelVariant{i}Spirv, sizeof(kMeshPixelVariant{i}Spirv)}},"
                    for i, (mask, bits, hw, (blends, tested, written)) in enumerate(MESH_VARIANTS)]
            arrays.append("\n".join(
                ["// PSMain's variants (build_shaders.py's MESH_VARIANTS): kMeshPixelVariant<n>",
                 "struct MeshVariantDef {", "    unsigned mask, bits;", "    bool hw;",
                 "    unsigned blends;  // a bit for each it may draw", "    bool tested, written;",
                
                 "    const unsigned char* dxbc;", "    unsigned long long dxbc_size;",
                 "    const unsigned char* spirv;", "    unsigned long long spirv_size;", "};",
                 f"inline constexpr int kNumMeshVariants = {len(MESH_VARIANTS)};",
                 f"inline constexpr MeshVariantDef kMeshVariantDefs[{max(1, len(rows))}] = {{"]
                + (rows or ["    {0u, 0u, false, 0u, false, false, nullptr, 0, nullptr, 0},"]) + ["};"]))
        header = "\n".join([
            f"// Generated by tools/shaders/build_shaders.py from {source_name}; don't edit.",
            *what,
            "#pragma once",
            "",
            "namespace band3::render::shaders {",
            "",
            "\n\n".join(arrays),
            "",
            "}  // namespace band3::render::shaders",
            "",
        ])
        with open(header_path, "w", newline="\n") as f:
            f.write(header)
        print(f"wrote {os.path.relpath(header_path, REPO)}")


if __name__ == "__main__":
    main()
