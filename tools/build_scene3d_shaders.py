#!/usr/bin/env python3
# build_scene3d_shaders.py
#
# Compiles the 3D view's HLSL shaders and writes their outputs as byte
# arrays into src/gui/sdl3/scene3d/scene3d_shaders.inc.
#
# Like tools/embed_lua.py, this is run by hand and its output is committed.
# The build does not invoke it, so no shader compiler becomes a build
# dependency. Re-run it after editing either .hlsl file and commit the source
# and the .inc together.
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
# SDL's Metal driver binds a stage's sampled textures at [[texture(n)]], their
# samplers at [[sampler(n)]] and its uniform buffers at [[buffer(n)]], each
# counted from 0, and vertex buffers from [[buffer(14)]] through
# [[stage_in]]. The SPIR-V already numbers its textures, samplers and uniform
# buffers that way within their sets, so spirv-cross is told to keep those
# numbers (--msl-decoration-binding). It renames the entry point "main" to
# "main0", which is what scene3d_gpu.c asks Metal for.
#
# Usage:
#   python3 tools/build_scene3d_shaders.py
#   python3 tools/build_scene3d_shaders.py --check
#       (exit 1 if the output would change instead of writing it)

import argparse
import glob
import os
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parent.parent
SHADER_DIR = REPO_ROOT / "src/gui/sdl3/scene3d/shaders"
OUTPUT = REPO_ROOT / "src/gui/sdl3/scene3d/scene3d_shaders.inc"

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
]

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


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--check", action="store_true",
                        help="Exit 1 if the output would change instead of "
                             "writing it.")
    args = parser.parse_args()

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

    content = "\n".join(lines)
    existing = OUTPUT.read_text(encoding="utf-8") if OUTPUT.exists() else None
    if existing == content:
        print("unchanged: " + str(OUTPUT.relative_to(REPO_ROOT)),
              file=sys.stderr)
        return 0
    if args.check:
        print("would update: " + str(OUTPUT.relative_to(REPO_ROOT)),
              file=sys.stderr)
        return 1
    OUTPUT.write_text(content, encoding="utf-8")
    print("wrote: " + str(OUTPUT.relative_to(REPO_ROOT)), file=sys.stderr)
    return 0


if __name__ == "__main__":
    sys.exit(main())
