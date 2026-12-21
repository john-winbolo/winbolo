#!/usr/bin/env python3
# build_scene3d_shaders.py
#
# Compiles the 3D view's HLSL shaders and writes their outputs as byte
# arrays into src/gui/sdl3/scene3d/scene3d_shaders.inc.
#
# Like tools/embed_lua.py, this is run by hand and its output is committed.
# The build does not invoke it, so no shader compiler becomes a build
# dependency. Re-run it after editing any .hlsl file in
# src/gui/sdl3/scene3d/shaders and commit the source and the .inc together.
#
# Three outputs per shader:
#   SPIR-V  for SDL's Vulkan driver (Linux, Steam Deck, Android, Windows)
#   DXIL    for SDL's Direct3D 12 driver (Windows)
#   MSL     Metal Shading Language source for SDL's Metal driver (macOS and
#           iOS), which Metal compiles when the shader is made. One source
#           serves both: the script makes the iOS form as well and stops if
#           the two ever differ.
#
# Three tools are used:
#   glslc        HLSL to SPIR-V. Ships in the Android NDK under
#                shader-tools/<host>/ and in the Vulkan SDK.
#   dxc          HLSL to DXIL. Ships in the Windows SDK as dxc.exe (run from
#                WSL through interop) and in the Vulkan SDK.
#   spirv-cross  SPIR-V (the bytes above) to MSL. Ships in the Vulkan SDK, or
#                build it from source into a build directory, which is one of
#                the places looked in:
#                  git clone --depth 1 --branch vulkan-sdk-1.4.321.0 \
#                      https://github.com/KhronosGroup/SPIRV-Cross.git \
#                      build/shadertools/SPIRV-Cross
#                  cmake -S build/shadertools/SPIRV-Cross \
#                      -B build/shadertools/SPIRV-Cross-build -G Ninja \
#                      -DCMAKE_BUILD_TYPE=Release \
#                      -DSPIRV_CROSS_ENABLE_TESTS=OFF
#                  ninja -C build/shadertools/SPIRV-Cross-build spirv-cross
#                The committed MSL was made with that tag; another version
#                may word the MSL differently, which --check reports.
# Each is found from the GLSLC / DXC / SPIRV_CROSS environment variable first,
# then PATH, then the usual install places.
#
# A second file, scene3d_shaders_metal.inc, holds the scene's fragment shader
# built as three for Metal alone (METAL_SHADERS; see the top of
# scene3d.frag.hlsl), as MSL only. It is written with the first, and --metal
# writes it alone, which needs glslc and spirv-cross but not dxc. Apple's
# compiler has stopped on MSL this script wrote without complaint, so after
# either file's MSL changes, build on a Mac and run the scene3d_metal_pipelines
# test (Scene3dShot --selftest), which makes every pipeline.
#
# SDL's Metal driver binds a stage's sampled textures at [[texture(n)]], their
# samplers at [[sampler(n)]] and its uniform buffers at [[buffer(n)]], each
# counted from 0, and vertex buffers from [[buffer(14)]] through
# [[stage_in]]. The SPIR-V already numbers its textures, samplers and uniform
# buffers that way within their sets, so spirv-cross is told to keep those
# numbers (--msl-decoration-binding). It renames the entry point "main" to
# "main0", which is what scene3d_gpu.c asks Metal for.
#
# --gles writes a separate file instead, scene3d_shaders_gles.inc, holding
# each shader as GLSL ES 3.00 source (WebGL2) made from the same SPIR-V by
# spirv-cross. Only the web build uses it, and it needs glslc and spirv-cross
# but not dxc. Before conversion the SPIR-V is given names (OpName), since
# glslc -O leaves none, so that the GLSL names say which SDL slot each
# resource is in and the two stages of a program agree:
#   vs_tex<n>_smp<m>  a vertex texture: SDL vertex sampler slot n, sampled
#                     with the sampler of slot m; fs_ the same for fragment.
#                     _fetch in place of _smp<m> is a texture only read with
#                     texelFetch.
#   VsUniforms<n>     the vertex uniform block of SDL slot n (instance vs_ubo<n>);
#                     FsUniforms<n> for fragment.
#   wb_a<n>           vertex input at location n (layout(location = n)).
#   wb_v<n>           the value passed from vertex to fragment at location n;
#                     GLSL ES 3.00 matches these by name, not location.
#   wb_o<n>           fragment output at location n.
# spirv-cross is run with --es --version 300, and on vertex shaders with
# --fixup-clipspace, which turns the [0, w] depth SDL's shaders write into
# the [-w, w] GL expects. Y is not flipped: SDL's clip space already has +Y
# up, as GL's does. spirv-cross makes a fragment shader's default float
# precision mediump; it is set to highp, the precision the shaders get on
# every other driver.
#
# --wgsl writes src/wasm/web/js/webshader_wgsl.js, used only by the web
# shader test (src/wasm/web/webshader.html): every shader above and the
# test's own smaller builds (WEB_TEST_SHADERS) as GLSL ES 3.00, made as for
# --gles, and as WGSL for WebGPU, made from the same SPIR-V by naga
# (naga-cli; NAGA names it). For WGSL the bindings are numbered as SDL's
# WebGPU driver binds them (spirv_rebind_samplers): a fragment shader has
# texture slot n at @group(2) @binding(2n), its sampler at @binding(2n + 1)
# and uniform slot n at @group(3) @binding(n); a vertex shader uses groups
# 0 and 1 the same way. A build whose SPIR-V is the same as an earlier one's is listed with
# "sameAs" in place of its sources.
#
# --wgsl-inc writes src/wasm/scene3d_shaders_wgsl.inc, which only the web
# build compiles: each shader of SHADERS above as WGSL text, made by naga with
# the bindings numbered as for --wgsl, under the same name stem as in
# scene3d_shaders.inc with "Wgsl" after it. scene3d_gpu.c takes these in
# place of scene3d_shaders.inc where SCENE3D_SHADERS_WGSL is defined. The entry
# point is "main". The texture slots in WGSL_DEPTH_SLOTS (the scene's shadow
# map) are declared texture_depth_2d, so that WebGPU reads the depth texture
# bound there as it is (wgsl_depth_slot). Needs glslc and naga.
#
# Usage:
#   python3 tools/build_scene3d_shaders.py
#   python3 tools/build_scene3d_shaders.py --check
#       (exit 1 if the output would change instead of writing it)
#   python3 tools/build_scene3d_shaders.py --gles [--check]
#       (the same for scene3d_shaders_gles.inc)
#   python3 tools/build_scene3d_shaders.py --wgsl [--check]
#       (the same for src/wasm/web/js/webshader_wgsl.js, below)
#   python3 tools/build_scene3d_shaders.py --wgsl-inc [--check]
#       (the same for src/wasm/scene3d_shaders_wgsl.inc)
#   python3 tools/build_scene3d_shaders.py --gles-js <file.js>
#       (write the GLSL in scene3d_shaders_gles.inc as a script that sets
#       window.WEBSHADER_SOURCES; the web build does this, no tools needed)

import argparse
import glob
import json
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parent.parent
SHADER_DIR = REPO_ROOT / "src/gui/sdl3/scene3d/shaders"
OUTPUT = REPO_ROOT / "src/gui/sdl3/scene3d/scene3d_shaders.inc"
GLES_OUTPUT = REPO_ROOT / "src/gui/sdl3/scene3d/scene3d_shaders_gles.inc"
METAL_OUTPUT = REPO_ROOT / "src/gui/sdl3/scene3d/scene3d_shaders_metal.inc"

# Options for spirv-cross's GLSL ES 3.00 output; vertex shaders add
# GLES_VERTEX_OPTIONS.
GLES_OPTIONS = ["--es", "--version", "300"]
GLES_VERTEX_OPTIONS = ["--fixup-clipspace"]

# Options for spirv-cross. MSL 2.1 is what every device SDL's Metal driver
# accepts can compile (macOS 10.14 and iOS 12 onwards).
MSL_OPTIONS = ["--msl", "--msl-version", "20100", "--msl-decoration-binding"]

# (source file, glslc stage, dxc profile, array name stem[, defines])
SHADERS = [
    ("scene3d.vert.hlsl", "vert", "vs_6_0", "kScene3dVert"),
    ("scene3d.frag.hlsl", "frag", "ps_6_0", "kScene3dFrag"),
    ("scene3d_screen.vert.hlsl", "vert", "vs_6_0", "kScene3dScreenVert"),
    ("scene3d_sky.frag.hlsl", "frag", "ps_6_0", "kScene3dSkyFrag"),
    ("scene3d_bloom.frag.hlsl", "frag", "ps_6_0", "kScene3dBloomFrag"),
    ("scene3d_final.frag.hlsl", "frag", "ps_6_0", "kScene3dFinalFrag"),
    ("scene3d_contact.frag.hlsl", "frag", "ps_6_0", "kScene3dContactFrag"),
    ("scene3d_outline.frag.hlsl", "frag", "ps_6_0", "kScene3dOutlineFrag"),
    # The scene's fragment shader again, also writing the distance into a
    # second image, for ultra quality's pipelines (scene3d_gpu.c).
    ("scene3d.frag.hlsl", "frag", "ps_6_0", "kScene3dFragDistance",
     ["SCENE3D_DISTANCE_TARGET"]),
    # The half-size image of smoke and fire (scene3d_gpu.c,
    # scene3dHalfSmoke): the solid picture's distances at half size, the pass
    # that lays the image over the picture, and the scene's fragment shader
    # again with only what a soft lobe needs left in it.
    ("scene3d_half.frag.hlsl", "frag", "ps_6_0", "kScene3dHalfDistanceFrag",
     ["SCENE3D_HALF_DISTANCE"]),
    ("scene3d_half.frag.hlsl", "frag", "ps_6_0", "kScene3dHalfLayFrag"),
    ("scene3d.frag.hlsl", "frag", "ps_6_0", "kScene3dFragLobes",
     ["SCENE3D_LOBES_ALONE"]),
]

# The scene's fragment shader as Metal draws with it, written into
# scene3d_shaders_metal.inc as MSL alone: three in place of kScene3dFrag and
# three in place of kScene3dFragDistance, each drawing its own materials (see
# the top of scene3d.frag.hlsl). (source file, glslc stage, name, defines)
METAL_SHADERS = [
    ("scene3d.frag.hlsl", "frag", "kScene3dFragRest",
     ["SCENE3D_SPLIT_REST"]),
    ("scene3d.frag.hlsl", "frag", "kScene3dFragWater",
     ["SCENE3D_SPLIT_WATER"]),
    ("scene3d.frag.hlsl", "frag", "kScene3dFragWhite",
     ["SCENE3D_SPLIT_WHITE"]),
    ("scene3d.frag.hlsl", "frag", "kScene3dFragRestDistance",
     ["SCENE3D_SPLIT_REST", "SCENE3D_DISTANCE_TARGET"]),
    ("scene3d.frag.hlsl", "frag", "kScene3dFragWaterDistance",
     ["SCENE3D_SPLIT_WATER", "SCENE3D_DISTANCE_TARGET"]),
    ("scene3d.frag.hlsl", "frag", "kScene3dFragWhiteDistance",
     ["SCENE3D_SPLIT_WHITE", "SCENE3D_DISTANCE_TARGET"]),
]

# The web shader test's own builds, written only by --wgsl: smaller forms of
# the shaders for quality levels below ultra (SCENE3D_QUALITY_MOST, see
# scene3d.frag.hlsl), and builds made only to measure how long a browser
# takes over a smaller shader (SCENE3D_MEASURE_*), which draw wrongly and
# are never shipped. (source file, glslc stage, name, defines)
WEB_TEST_SHADERS = [
    ("scene3d.frag.hlsl", "frag", "kScene3dFragLow",
     ["SCENE3D_QUALITY_MOST=0"]),
    ("scene3d.frag.hlsl", "frag", "kScene3dFragMedium",
     ["SCENE3D_QUALITY_MOST=1"]),
    ("scene3d.frag.hlsl", "frag", "kScene3dFragHigh",
     ["SCENE3D_QUALITY_MOST=2"]),
    ("scene3d_sky.frag.hlsl", "frag", "kScene3dSkyFragLow",
     ["SCENE3D_QUALITY_MOST=0"]),
    ("scene3d_final.frag.hlsl", "frag", "kScene3dFinalFragHigh",
     ["SCENE3D_QUALITY_MOST=2"]),
    ("scene3d.frag.hlsl", "frag", "kScene3dFragLowPlain",
     ["SCENE3D_QUALITY_MOST=0", "SCENE3D_MEASURE_PLAIN_LOOK"]),
    ("scene3d.frag.hlsl", "frag", "kScene3dFragLowGround",
     ["SCENE3D_QUALITY_MOST=0", "SCENE3D_MEASURE_MATERIAL=3"]),
    ("scene3d.frag.hlsl", "frag", "kScene3dFragLowWater",
     ["SCENE3D_QUALITY_MOST=0", "SCENE3D_MEASURE_MATERIAL=2"]),
    ("scene3d.frag.hlsl", "frag", "kScene3dFragLowPlainGround",
     ["SCENE3D_QUALITY_MOST=0", "SCENE3D_MEASURE_PLAIN_LOOK",
      "SCENE3D_MEASURE_MATERIAL=3"]),
]
WGSL_OUTPUT = REPO_ROOT / "src/wasm/web/js/webshader_wgsl.js"
WGSL_INC_OUTPUT = REPO_ROOT / "src/wasm/scene3d_shaders_wgsl.inc"

# Options for naga's WGSL output. SDL's shaders already put +Y up in clip
# space, as WebGPU does, so naga must not flip Y as it would for Vulkan's.
NAGA_OPTIONS = ["--keep-coordinate-space"]

# WGSL only allows derivatives, and sampling that picks its own mip level,
# where every pixel of a quad is known to take the same path; the shaders do
# both inside branches on values read per pixel, as HLSL and GLSL allow. The
# directive turns that check off for the whole module.
WGSL_HEADER = "diagnostic(off, derivative_uniformity);\n\n"

# Fragment texture slots that hold a depth texture, by source file, for
# --wgsl-inc. HLSL declares them as Texture2D and reads them with
# SampleLevel(..., 0).r through a nearest-pixel sampler (scene3d_gpu.c binds
# samplerNearest there); WebGPU reads a depth texture only where the shader
# declares texture_depth_2d, so wgsl_depth_slot turns each such slot into one.
# scene3d.frag.hlsl's slot 1 is the shadow map (uShadowMap).
WGSL_DEPTH_SLOTS = {"scene3d.frag.hlsl": (1,)}

BYTES_PER_LINE = 12


def find_tool(env_name, names, patterns):
    """The first of: the environment variable, a name on PATH, the newest
    file matching one of the glob patterns."""
    env = os.environ.get(env_name)
    if env:
        return env
    for name in names:
        found = shutil.which(name)
        if found:
            return found
    for pattern in patterns:
        matches = sorted(glob.glob(os.path.expanduser(pattern)))
        if matches:
            return matches[-1]
    return None


def tool_path(tool, path):
    """A path in the form the tool reads: a Windows program run from WSL
    takes Windows paths."""
    if tool.lower().endswith(".exe") and shutil.which("wslpath"):
        return subprocess.check_output(["wslpath", "-w", str(path)],
                                       text=True).strip()
    return str(path)


def run(cmd):
    result = subprocess.run(cmd, capture_output=True, text=True)
    if result.returncode != 0:
        print("error: " + " ".join(cmd), file=sys.stderr)
        print(result.stdout + result.stderr, file=sys.stderr)
        sys.exit(1)


def render_array(symbol, data):
    lines = [f"static const unsigned char {symbol}[] = {{"]
    for start in range(0, len(data), BYTES_PER_LINE):
        chunk = data[start:start + BYTES_PER_LINE]
        lines.append("    " + " ".join(f"0x{b:02x}," for b in chunk))
    lines.append("};")
    lines.append("")
    return lines


def spirv_name_instruction(target, name):
    data = name.encode("utf-8") + b"\0"
    data += b"\0" * (-len(data) % 4)
    words = list(struct.unpack(f"<{len(data) // 4}I", data))
    return [((2 + len(words)) << 16) | 5, target] + words


def name_spirv(code, stage):
    """The SPIR-V with names for its textures, samplers, uniform blocks and
    located inputs and outputs (see the header), added after any names it
    has so that they are the ones used."""
    words = list(struct.unpack(f"<{len(code) // 4}I", code))
    decorations = {}  # id -> {decoration: value}
    pointers = {}     # pointer type id -> pointee type id
    opcodes = {}      # type id -> opcode
    variables = []    # (id, pointer type, storage class)
    insert_at = None
    index = 5
    while index < len(words):
        count, op = words[index] >> 16, words[index] & 0xFFFF
        ins = words[index:index + count]
        if op in (15, 16, 331):        # OpEntryPoint, OpExecutionMode(Id)
            insert_at = index + count
        elif op in (2, 3, 4, 5, 6, 7):  # debug instructions
            insert_at = index + count
        elif op == 71 and len(ins) >= 3:  # OpDecorate
            decorations.setdefault(ins[1], {})[ins[2]] = (
                ins[3] if len(ins) > 3 else None)
        elif op == 32:                  # OpTypePointer
            pointers[ins[1]] = ins[3]
        elif op in (25, 26, 27, 30):    # image, sampler, sampled image, struct
            opcodes[ins[1]] = op
        elif op == 59:                  # OpVariable
            variables.append((ins[2], ins[1], ins[3]))
        index += count

    prefix = "vs_" if stage == "vert" else "fs_"
    block = "VsUniforms" if stage == "vert" else "FsUniforms"
    names = []
    for var, pointer, storage in variables:
        decor = decorations.get(var, {})
        pointee = pointers.get(pointer)
        kind = opcodes.get(pointee)
        binding = decor.get(33)
        location = decor.get(30)
        if storage == 0 and binding is not None:  # UniformConstant
            if kind in (25, 27):
                names.append((var, f"{prefix}tex{binding}"))
            elif kind == 26:
                names.append((var, f"{prefix}smp{binding}"))
        elif storage == 2 and binding is not None and kind == 30:  # Uniform
            names.append((var, f"{prefix}ubo{binding}"))
            names.append((pointee, f"{block}{binding}"))
        elif storage in (1, 3) and location is not None:  # Input, Output
            if stage == "vert":
                stem = "wb_a" if storage == 1 else "wb_v"
            else:
                stem = "wb_v" if storage == 1 else "wb_o"
            names.append((var, f"{stem}{location}"))

    added = []
    for target, name in names:
        added += spirv_name_instruction(target, name)
    words[insert_at:insert_at] = added
    return struct.pack(f"<{len(words)}I", *words)


# spirv-cross names a texture and the sampler it is used with together
# SPIRV_Cross_Combined<texture><sampler>, or with SPIRV_Cross_DummySampler for
# one read with texelFetch alone.
COMBINED_NAME = re.compile(
    r"SPIRV_Cross_Combined(vs_|fs_)tex(\d+)"
    r"(?:(?:vs_|fs_)smp(\d+)|SPIRV_Cross_DummySampler)")


def gles_tidy(text, stage):
    text = COMBINED_NAME.sub(
        lambda m: f"{m.group(1)}tex{m.group(2)}_" +
        (f"smp{m.group(3)}" if m.group(3) is not None else "fetch"), text)
    if stage == "frag":
        text = text.replace("precision mediump float;",
                            "precision highp float;", 1)
    return text


def c_string_lines(text):
    lines = []
    for line in text.splitlines():
        escaped = line.replace("\\", "\\\\").replace('"', '\\"')
        lines.append(f'    "{escaped}\\n"')
    return lines


def build_gles(glslc, spirv_cross, check):
    lines = [
        "/* src/gui/sdl3/scene3d/scene3d_shaders_gles.inc -- generated by",
        " * tools/build_scene3d_shaders.py --gles. Do not hand-edit; re-run it",
        " * after changing a file in src/gui/sdl3/scene3d/shaders/.",
        " *",
        " * The 3D view's shaders as GLSL ES 3.00 source for WebGL2, made by",
        " * spirv-cross from the SPIR-V in scene3d_shaders.inc. Only the web",
        " * build uses this file. The script's header says how resources are",
        " * named: fs_tex<n>_smp<m> is fragment texture slot n with sampler",
        " * slot m, FsUniforms<n> fragment uniform slot n, wb_v<n> the value",
        " * passed from vertex to fragment at location n; vs_ for vertex.",
        " */",
        "",
    ]
    stems = []
    with tempfile.TemporaryDirectory() as tmp:
        for entry in SHADERS:
            source, stage, _profile, stem = entry[:4]
            defines = entry[4] if len(entry) > 4 else []
            spv = Path(tmp) / (stem + ".spv")
            named = Path(tmp) / (stem + ".named.spv")
            glsl = Path(tmp) / (stem + ".glsl")
            run([glslc, "-x", "hlsl", f"-fshader-stage={stage}",
                 "-fentry-point=main", "-O"] +
                [f"-D{name}" for name in defines] +
                [str(SHADER_DIR / source), "-o", str(spv)])
            named.write_bytes(name_spirv(spv.read_bytes(), stage))
            options = GLES_OPTIONS + (
                GLES_VERTEX_OPTIONS if stage == "vert" else [])
            run([spirv_cross] + options + [str(named), "--output", str(glsl)])
            text = gles_tidy(glsl.read_text(encoding="utf-8"), stage)
            lines.append(f"static const char {stem}Gles[] =")
            lines += c_string_lines(text)
            lines[-1] += ";"
            lines.append("")
            stems.append((stem, "vertex" if stage == "vert" else "fragment"))

    lines.append("/* Every shader above, by name, with its stage. */")
    lines.append("static const char *const kScene3dGlesNames[] = {")
    lines += [f'    "{stem}",' for stem, _ in stems]
    lines.append("};")
    lines.append("static const char *const kScene3dGlesStages[] = {")
    lines += [f'    "{stage}",' for _, stage in stems]
    lines.append("};")
    lines.append("static const char *const kScene3dGlesSources[] = {")
    lines += [f"    {stem}Gles," for stem, _ in stems]
    lines.append("};")
    lines.append("")
    return write_output(GLES_OUTPUT, "\n".join(lines), check)


def spirv_rebind_samplers(code):
    """The SPIR-V with each texture and sampler binding numbered the way
    SDL's WebGPU driver binds them, as WGSL needs no two resources of a set
    to share a binding: SDL numbers a stage's textures and samplers from 0
    each, the texture and the sampler of a slot alike, and its WebGPU driver
    puts slot n's texture at binding 2n and its sampler at 2n + 1."""
    words = list(struct.unpack(f"<{len(code) // 4}I", code))
    binding_at = {}   # id -> index of its Binding value
    pointers = {}
    opcodes = {}
    variables = []
    index = 5
    while index < len(words):
        count, op = words[index] >> 16, words[index] & 0xFFFF
        ins = words[index:index + count]
        if op == 71 and len(ins) >= 4 and ins[2] == 33:
            binding_at[ins[1]] = index + 3
        elif op == 32:
            pointers[ins[1]] = ins[3]
        elif op in (25, 26, 27):
            opcodes[ins[1]] = op
        elif op == 59 and ins[3] == 0:  # UniformConstant
            variables.append((ins[2], opcodes.get(pointers.get(ins[1]))))
        index += count
    for var, kind in variables:
        if var not in binding_at:
            continue
        if kind in (25, 27):
            words[binding_at[var]] *= 2
        elif kind == 26:
            words[binding_at[var]] = words[binding_at[var]] * 2 + 1
    return struct.pack(f"<{len(words)}I", *words)


def wgsl_depth_slot(text, slot, where):
    """naga's WGSL with fragment texture slot `slot` declared as
    texture_depth_2d. Every read of it must be textureSampleLevel with the
    slot's own sampler at level 0, which naga writes from HLSL's
    SampleLevel(sampler, uv, 0); each becomes the same read of the depth
    texture (level 0 given as an integer, as WGSL takes it for a depth
    texture), its value spread over a vec4 so that the .x the code goes on to
    take is the depth, as the float texture's red was. Anything else stops
    the script, as the slot could then not be read the same way."""
    def stop(why):
        print(f"error: {where}: texture slot {slot}: {why}", file=sys.stderr)
        sys.exit(1)

    texture_decl = re.search(
        rf"@group\(2\) @binding\({2 * slot}\)\nvar (\w+): texture_2d<f32>;\n",
        text)
    sampler_decl = re.search(
        rf"@group\(2\) @binding\({2 * slot + 1}\)\nvar (\w+): sampler;\n", text)
    if texture_decl is None or sampler_decl is None:
        stop("not declared as texture_2d<f32> with a sampler")
    texture, sampler = texture_decl.group(1), sampler_decl.group(1)
    text = (text[:texture_decl.start()] +
            texture_decl.group(0).replace("texture_2d<f32>",
                                          "texture_depth_2d") +
            text[texture_decl.end():])
    call = f"textureSampleLevel({texture}, {sampler}, "
    out = []
    at = 0
    reads = 0
    for use in re.finditer(rf"\b{texture}\b", text):
        start = use.start()
        if start < at:
            continue
        if text.startswith(f"var {texture}: ", start - 4):
            continue
        open_at = start - len("textureSampleLevel(")
        if not text.startswith(call, open_at):
            stop(f"{texture} is used other than by {call.strip()}...)")
        depth = 0
        end = open_at + len("textureSampleLevel")
        last_comma = None
        for i in range(end, len(text)):
            if text[i] == "(":
                depth += 1
            elif text[i] == ")":
                depth -= 1
                if depth == 0:
                    end = i
                    break
            elif text[i] == "," and depth == 1:
                last_comma = i
        else:
            stop("a read of it does not close")
        if text[last_comma + 1:end].strip() != "0f":
            stop("a read of it is not at level 0")
        out.append(text[at:open_at])
        out.append("vec4<f32>(" + text[open_at:last_comma] + ", 0i))")
        at = end + 1
        reads += 1
    if reads == 0:
        stop("never read")
    out.append(text[at:])
    return "".join(out)


def build_wgsl(glslc, spirv_cross, naga, check):
    """Every shader, and the web test's own builds (WEB_TEST_SHADERS), as
    GLSL ES 3.00 and WGSL, in a script for the web shader test alone."""
    shaders = {}
    spirv_of = {}
    entries = [(e[0], e[1], e[3], e[4] if len(e) > 4 else [])
               for e in SHADERS] + WEB_TEST_SHADERS
    with tempfile.TemporaryDirectory() as tmp:
        for source, stage, name, defines in entries:
            spv = Path(tmp) / (name + ".spv")
            named = Path(tmp) / (name + ".named.spv")
            rebound = Path(tmp) / (name + ".wgsl.spv")
            glsl = Path(tmp) / (name + ".glsl")
            wgsl = Path(tmp) / (name + ".wgsl")
            run([glslc, "-x", "hlsl", f"-fshader-stage={stage}",
                 "-fentry-point=main", "-O"] +
                [f"-D{define}" for define in defines] +
                [str(SHADER_DIR / source), "-o", str(spv)])
            code = spv.read_bytes()
            entry = {"stage": "vertex" if stage == "vert" else "fragment",
                     "defines": defines, "spirvBytes": len(code)}
            same = spirv_of.get(code)
            if same is not None:
                # Nothing the defines turn off is in this one's code.
                entry["sameAs"] = same
                shaders[name] = entry
                continue
            spirv_of[code] = name
            named.write_bytes(name_spirv(code, stage))
            options = GLES_OPTIONS + (
                GLES_VERTEX_OPTIONS if stage == "vert" else [])
            run([spirv_cross] + options + [str(named), "--output", str(glsl)])
            entry["glsl"] = gles_tidy(glsl.read_text(encoding="utf-8"), stage)
            rebound.write_bytes(spirv_rebind_samplers(code))
            run([naga] + NAGA_OPTIONS + [str(rebound), str(wgsl)])
            entry["wgsl"] = WGSL_HEADER + wgsl.read_text(encoding="utf-8")
            shaders[name] = entry
    out = ("// src/wasm/web/js/webshader_wgsl.js -- generated by\n"
           "// tools/build_scene3d_shaders.py --wgsl. Do not hand-edit.\n"
           "// The 3D view's shaders, and the web shader test's own smaller\n"
           "// builds of them, as GLSL ES 3.00 and WGSL, for that test alone.\n"
           "self.WEBSHADER_WGSL = " + json.dumps(shaders, indent=1) + ";\n")
    return write_output(WGSL_OUTPUT, out, check)


def build_wgsl_inc(glslc, naga, check):
    """Every shader of SHADERS as WGSL text in a C file for the web build."""
    lines = [
        "/* src/wasm/scene3d_shaders_wgsl.inc -- generated by",
        " * tools/build_scene3d_shaders.py --wgsl-inc. Do not hand-edit; re-run",
        " * it after changing a file in src/gui/sdl3/scene3d/shaders/.",
        " *",
        " * The 3D view's shaders as WGSL for WebGPU, made by naga from the",
        " * same SPIR-V as scene3d_shaders.inc, with entry point \"main\". Only",
        " * the web build compiles this file (scene3d_gpu.c reads it in place of",
        " * scene3d_shaders.inc where SCENE3D_SHADERS_WGSL is defined). A",
        " * vertex shader's textures and samplers are in @group(0) and its",
        " * uniforms in @group(1); a fragment shader's in @group(2) and",
        " * @group(3). Texture slot n is @binding(2n), its sampler",
        " * @binding(2n + 1), and uniform slot n @binding(n). The scene's",
        " * shadow map (fragment texture slot 1 of kScene3dFrag and",
        " * kScene3dFragDistance) is a texture_depth_2d.",
        " */",
        "",
    ]
    with tempfile.TemporaryDirectory() as tmp:
        for entry in SHADERS:
            source, stage, _profile, stem = entry[:4]
            defines = entry[4] if len(entry) > 4 else []
            spv = Path(tmp) / (stem + ".spv")
            rebound = Path(tmp) / (stem + ".wgsl.spv")
            wgsl = Path(tmp) / (stem + ".wgsl")
            run([glslc, "-x", "hlsl", f"-fshader-stage={stage}",
                 "-fentry-point=main", "-O"] +
                [f"-D{name}" for name in defines] +
                [str(SHADER_DIR / source), "-o", str(spv)])
            rebound.write_bytes(spirv_rebind_samplers(spv.read_bytes()))
            run([naga] + NAGA_OPTIONS + [str(rebound), str(wgsl)])
            text = WGSL_HEADER + wgsl.read_text(encoding="utf-8")
            for slot in WGSL_DEPTH_SLOTS.get(source, ()):
                text = wgsl_depth_slot(text, slot, stem)
            lines.append(f"static const char {stem}Wgsl[] =")
            lines += c_string_lines(text)
            lines[-1] += ";"
            lines.append("")
    return write_output(WGSL_INC_OUTPUT, "\n".join(lines), check)


def build_metal(glslc, spirv_cross, check):
    """scene3d_shaders_metal.inc: METAL_SHADERS as MSL."""
    lines = [
        "/* src/gui/sdl3/scene3d/scene3d_shaders_metal.inc -- generated by",
        " * tools/build_scene3d_shaders.py (with scene3d_shaders.inc, or alone",
        " * by --metal). Do not hand-edit; re-run the generator after changing",
        " * a file in src/gui/sdl3/scene3d/shaders/ and commit the source and",
        " * this file together.",
        " *",
        " * The scene's fragment shader as SDL's Metal driver draws with it, on",
        " * macOS and iOS: built as three, each drawing its own materials (see",
        " * the top of scene3d.frag.hlsl), as Metal Shading Language source made",
        " * from SPIR-V by spirv-cross, with entry point \"main0\".",
        " */",
        "",
    ]
    with tempfile.TemporaryDirectory() as tmp:
        for source, stage, stem, defines in METAL_SHADERS:
            spv = Path(tmp) / (stem + ".spv")
            msl = Path(tmp) / (stem + ".metal")
            msl_ios = Path(tmp) / (stem + ".ios.metal")
            run([glslc, "-x", "hlsl", f"-fshader-stage={stage}",
                 "-fentry-point=main", "-O"] +
                [f"-D{name}" for name in defines] +
                [str(SHADER_DIR / source), "-o", str(spv)])
            run([spirv_cross] + MSL_OPTIONS +
                [str(spv), "--output", str(msl)])
            run([spirv_cross] + MSL_OPTIONS +
                ["--msl-ios", str(spv), "--output", str(msl_ios)])
            if msl.read_bytes() != msl_ios.read_bytes():
                print(f"error: {stem}: spirv-cross wrote different MSL for "
                      "iOS and macOS; scene3d_gpu.c carries one",
                      file=sys.stderr)
                return 1
            lines += render_array(stem + "Msl", msl.read_bytes())
    return write_output(METAL_OUTPUT, "\n".join(lines), check)


def write_output(path, content, check):
    existing = path.read_text(encoding="utf-8") if path.exists() else None
    if existing == content:
        print("unchanged: " + str(path.relative_to(REPO_ROOT)),
              file=sys.stderr)
        return 0
    if check:
        print("would update: " + str(path.relative_to(REPO_ROOT)),
              file=sys.stderr)
        return 1
    path.write_text(content, encoding="utf-8")
    print("wrote: " + str(path.relative_to(REPO_ROOT)), file=sys.stderr)
    return 0


def write_gles_js(out_path):
    """scene3d_shaders_gles.inc's shaders as a script for a page that cannot
    read the C file."""
    text = GLES_OUTPUT.read_text(encoding="utf-8")
    sources = {}
    for match in re.finditer(r"static const char (\w+)Gles\[\] =\n(.*?);\n",
                             text, re.S):
        parts = re.findall(r'^    "((?:[^"\\]|\\.)*)"$', match.group(2), re.M)
        sources[match.group(1)] = "".join(
            re.sub(r"\\(.)", lambda m: "\n" if m.group(1) == "n"
                   else m.group(1), part) for part in parts)
    names = re.search(r"kScene3dGlesNames\[\] = \{\n(.*?)\};", text, re.S)
    stage_list = re.search(r"kScene3dGlesStages\[\] = \{\n(.*?)\};", text,
                           re.S)
    names = re.findall(r'"(\w+)"', names.group(1))
    stage_list = re.findall(r'"(\w+)"', stage_list.group(1))
    stages = dict(zip(names, stage_list))
    shaders = {name: {"stage": stages[name], "source": sources[name]}
               for name in names}
    out = ("// Generated by tools/build_scene3d_shaders.py --gles-js from\n"
           "// src/gui/sdl3/scene3d/scene3d_shaders_gles.inc.\n"
           "window.WEBSHADER_SOURCES = " + json.dumps(shaders, indent=1) +
           ";\n")
    Path(out_path).write_text(out, encoding="utf-8")
    return 0


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--check", action="store_true",
                        help="Exit 1 if the output would change instead of "
                             "writing it.")
    parser.add_argument("--gles", action="store_true",
                        help="Write the GLSL ES 3.00 forms into "
                             "scene3d_shaders_gles.inc instead (web build).")
    parser.add_argument("--gles-js", metavar="FILE",
                        help="Write scene3d_shaders_gles.inc's shaders as a "
                             "script setting window.WEBSHADER_SOURCES.")
    parser.add_argument("--wgsl", action="store_true",
                        help="Write the shaders and the web test's own "
                             "builds as GLSL and WGSL into "
                             "src/wasm/web/js/webshader_wgsl.js instead.")
    parser.add_argument("--wgsl-inc", action="store_true",
                        help="Write the shaders as WGSL into "
                             "src/wasm/scene3d_shaders_wgsl.inc instead "
                             "(web build).")
    parser.add_argument("--metal", action="store_true",
                        help="Write only scene3d_shaders_metal.inc, the "
                             "scene's fragment shader as Metal draws with "
                             "it (needs no dxc).")
    args = parser.parse_args()

    if args.gles_js:
        return write_gles_js(args.gles_js)

    glslc = find_tool("GLSLC", ["glslc"], [
        "~/Android/Sdk/ndk/*/shader-tools/linux-x86_64/glslc",
        "~/Library/Android/sdk/ndk/*/shader-tools/darwin-x86_64/glslc",
    ])
    dxc = find_tool("DXC", ["dxc", "dxc.exe"], [
        "/mnt/c/Program Files (x86)/Windows Kits/10/bin/10.*/x64/dxc.exe",
    ])
    spirv_cross = find_tool("SPIRV_CROSS", ["spirv-cross"], [
        str(REPO_ROOT / "build*/shadertools/SPIRV-Cross-build/spirv-cross"),
        "~/VulkanSDK/*/x86_64/bin/spirv-cross",
        "~/VulkanSDK/*/macOS/bin/spirv-cross",
    ])
    if args.wgsl_inc:
        naga = find_tool("NAGA", ["naga"], [])
        if not glslc or not naga:
            print("error: --wgsl-inc needs glslc and naga; set GLSLC and "
                  f"NAGA. Found glslc={glslc} naga={naga}", file=sys.stderr)
            return 1
        return build_wgsl_inc(glslc, naga, args.check)
    if args.wgsl:
        naga = find_tool("NAGA", ["naga"], [])
        if not glslc or not spirv_cross or not naga:
            print("error: --wgsl needs glslc, spirv-cross and naga; set "
                  f"GLSLC, SPIRV_CROSS and NAGA. Found glslc={glslc} "
                  f"spirv-cross={spirv_cross} naga={naga}", file=sys.stderr)
            return 1
        return build_wgsl(glslc, spirv_cross, naga, args.check)
    if args.gles:
        if not glslc or not spirv_cross:
            print("error: --gles needs glslc and spirv-cross; set GLSLC and "
                  f"SPIRV_CROSS. Found glslc={glslc} "
                  f"spirv-cross={spirv_cross}", file=sys.stderr)
            return 1
        return build_gles(glslc, spirv_cross, args.check)
    if args.metal:
        if not glslc or not spirv_cross:
            print("error: --metal needs glslc and spirv-cross; set GLSLC and "
                  f"SPIRV_CROSS. Found glslc={glslc} "
                  f"spirv-cross={spirv_cross}", file=sys.stderr)
            return 1
        return build_metal(glslc, spirv_cross, args.check)
    if not glslc or not dxc or not spirv_cross:
        print("error: need glslc, dxc and spirv-cross; set GLSLC, DXC and "
              f"SPIRV_CROSS. Found glslc={glslc} dxc={dxc} "
              f"spirv-cross={spirv_cross}", file=sys.stderr)
        return 1

    lines = [
        "/* src/gui/sdl3/scene3d/scene3d_shaders.inc -- generated by",
        " * tools/build_scene3d_shaders.py. Do not hand-edit; re-run the",
        " * generator after changing a file in src/gui/sdl3/scene3d/shaders/",
        " * and commit the source and this file together.",
        " *",
        " * SPIR-V is for SDL's Vulkan driver and DXIL for its Direct3D 12",
        " * driver. Both are compiled from the same HLSL with entry point",
        " * \"main\". MSL, for SDL's Metal driver on macOS and iOS, is",
        " * Metal Shading Language source made from the SPIR-V by",
        " * spirv-cross, with entry point \"main0\".",
        " */",
        "",
    ]

    with tempfile.TemporaryDirectory() as tmp:
        for entry in SHADERS:
            source, stage, profile, stem = entry[:4]
            defines = entry[4] if len(entry) > 4 else []
            src = SHADER_DIR / source
            spv = Path(tmp) / (stem + ".spv")
            dxil = Path(tmp) / (stem + ".dxil")
            run([glslc, "-x", "hlsl", f"-fshader-stage={stage}",
                 "-fentry-point=main", "-O"] +
                [f"-D{name}" for name in defines] + [str(src), "-o", str(spv)])
            run([dxc, "-nologo", "-T", profile, "-E", "main"] +
                [arg for name in defines for arg in ("-D", name)] +
                ["-Fo", tool_path(dxc, dxil), tool_path(dxc, src)])
            msl = Path(tmp) / (stem + ".metal")
            msl_ios = Path(tmp) / (stem + ".ios.metal")
            run([spirv_cross] + MSL_OPTIONS +
                [str(spv), "--output", str(msl)])
            run([spirv_cross] + MSL_OPTIONS +
                ["--msl-ios", str(spv), "--output", str(msl_ios)])
            if msl.read_bytes() != msl_ios.read_bytes():
                print(f"error: {source}: spirv-cross wrote different MSL "
                      "for iOS and macOS; scene3d_gpu.c carries one",
                      file=sys.stderr)
                return 1
            lines += render_array(stem + "Spirv", spv.read_bytes())
            lines += render_array(stem + "Dxil", dxil.read_bytes())
            lines += render_array(stem + "Msl", msl.read_bytes())

    changed = write_output(OUTPUT, "\n".join(lines), args.check)
    return build_metal(glslc, spirv_cross, args.check) or changed


if __name__ == "__main__":
    sys.exit(main())
