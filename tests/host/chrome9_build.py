"""Whole-source qualification helpers for the pinned VX900 stack.

This is not a runtime driver recipe. Full-module probes intentionally report
missing services; successful shader compilation does not admit the device.
"""
from pathlib import Path
import hashlib
import json
import runpy
import subprocess

ROOT = Path(__file__).resolve().parents[2]
UPSTREAM = ROOT / "third_party/via-chrome9-f27a5925"
KERNEL = UPSTREAM / "linux/drivers/gpu/drm/chrome9"
MESA = UPSTREAM / "mesa/src/gallium/drivers/chrome9"
OUT = ROOT / "build/host/chromeh6"


def run(command, **kwargs):
    print("+", " ".join(map(str, command)), flush=True)
    return subprocess.run(list(map(str, command)), check=True, **kwargs)


def integrity():
    manifest = json.loads((UPSTREAM / "UPSTREAM.json").read_text())
    assert manifest["commit"] == "f27a5925a27d3420b7ffac73e6ec3d6c28ba1543"
    assert manifest["target"]["pci"] == "1106:7122"
    for item in manifest["files"]:
        data = (UPSTREAM / item["path"]).read_bytes()
        assert len(data) == item["bytes"], item["path"]
        assert hashlib.sha256(data).hexdigest() == item["sha256"], item["path"]
        blob = b"blob " + str(len(data)).encode() + b"\0" + data
        assert hashlib.sha1(blob).hexdigest() == item["git_blob"], item["path"]
    assert (UPSTREAM / "linux/include/uapi/drm/chrome9_drm.h").read_bytes() == (
        UPSTREAM / "mesa/include/drm-uapi/chrome9_drm.h").read_bytes()
    return manifest


def kernel_view():
    """Keep the complete fragment unit; adapt two Linux API expressions.

    Linux 7.2 slab.h defines kzalloc_obj(P) as one sizeof(P) zeroed object,
    with GFP_KERNEL when flags are omitted. Linux 6.1 has kzalloc instead.
    Its older max macro also needs an explicit common comparison type.
    Neither adaptation changes shader validation or hardware encoding.
    """
    text = (KERNEL / "chrome9_fragment.c").read_text()
    changes = {
        "program = kzalloc_obj(*program);":
            "program = kzalloc(sizeof(*program), GFP_KERNEL);",
        "max(width, source->swizzle[component] + 1)":
            "max_t(unsigned int, width, source->swizzle[component] + 1)",
    }
    for old, new in changes.items():
        assert text.count(old) == 1, old
        text = text.replace(old, new)
    dest = OUT / "view/chrome9_fragment.c"
    dest.parent.mkdir(parents=True, exist_ok=True)
    dest.write_text(text)
    return dest


def linux_recipe():
    return runpy.run_path(str(ROOT / "src/kernel/drivers/video/linuxdrm/build.py"))


def kernel_flags(source, target=False):
    recipe = linux_recipe()
    flags = (runpy.run_path(str(ROOT / "scripts/build_kernel.py"))["CFLAGS"]
             if target else ["-O1", "-g", "-Wall", "-Wextra", "-Werror", "-ffreestanding",
                             "-Wno-unused-parameter", "-fsanitize=address,undefined",
                             "-fno-sanitize-recover=all", "-fno-omit-frame-pointer",
                             "-mllvm", "-asan-globals-live-support=0"])
    return [*flags, *recipe["flags"](source), *recipe["includes"](),
            "-I", str(ROOT / "third_party/linux-drm-6.1.100/include/uapi/drm"),
            "-I", str(UPSTREAM / "linux/include/uapi"), "-I", str(KERNEL)]


def mesa_flags():
    # These three independent units use only scalar util macros/bitscan,
    # not the Gallium/NIR screen/context ABI of the older Mesa core.
    return ["-std=gnu17", "-O1", "-g", "-Wall", "-Wextra", "-Werror",
            "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
            "-fno-omit-frame-pointer", "-mllvm", "-asan-globals-live-support=0", "-I", str(MESA),
            "-I", str(UPSTREAM / "mesa/include"),
            "-I", str(ROOT / "third_party/mesa-21.3.9/include"),
            "-I", str(ROOT / "third_party/mesa-21.3.9/include/drm-uapi"),
            "-I", str(ROOT / "third_party/mesa-21.3.9/src")]


def strong_symbols(path):
    text = subprocess.check_output(["nm", "-g", "--defined-only", str(path)], text=True)
    return {row[-1] for line in text.splitlines()
            if len(row := line.split()) == 3 and row[1] in "TDBRSC"}


def no_collisions(objects):
    definitions = {}
    for obj in objects:
        for symbol in strong_symbols(obj):
            assert symbol not in definitions, (symbol, definitions.get(symbol), obj)
            definitions[symbol] = obj
    print("nm: no duplicate strong definitions across", len(objects), "objects", flush=True)


def kernel_shaders(target=False):
    folder = OUT / ("kernel" if target else "native")
    folder.mkdir(parents=True, exist_ok=True)
    objects = []
    for source in [kernel_view(), KERNEL / "chrome9_vertex.c"]:
        obj = folder / (source.stem + ".o")
        run(["clang", *kernel_flags(source, target), "-fstack-usage", "-c", source, "-o", obj])
        objects.append(obj)
    no_collisions(objects)
    if target:
        build = runpy.run_path(str(ROOT / "scripts/build_kernel.py"))
        for obj in objects:
            dis = subprocess.check_output(["llvm-objdump", "-d", "--no-show-raw-insn", str(obj)], text=True)
            assert not build["audit_disassembly"](dis, {}), obj
            for line in obj.with_suffix(".su").read_text().splitlines():
                assert int(line.split("\t")[1]) <= 4096, line
        undefined = set()
        for obj in objects:
            undefined.update(line.split()[-1] for line in subprocess.check_output(
                ["nm", "-u", str(obj)], text=True).splitlines())
        allowed = {"memset", "memcpy", "memcmp", "ldrm_kmalloc", "ldrm_krealloc",
                   "ldrm_kfree", "ldrm_printk", "ldrm_memchr_inv", "chrome9_einval",
                   "chrome9_engine_capabilities2", "chrome9_texture_project_enabled",
                   "__stack_chk_fail", "__stack_chk_guard"}
        assert undefined <= allowed, undefined - allowed
        print("i686: whole shader units, no FPU/SIMD, frames <=4096, bounded external seam", flush=True)
    return objects


def dependency_probe():
    """Compile every production unit against the existing service/core APIs.

    Return failure when the full port does not compile. Do not mask errors
    with replacement headers, missing-service stubs or selective omissions.
    """
    records = []
    units = [("kernel", path, kernel_flags(path, target=True))
             for path in sorted(KERNEL.glob("*.c"))]
    core = ROOT / "third_party/mesa-21.3.9"
    flags = mesa_flags() + json.loads((ROOT / "sdk/gallium/manifest.json").read_text())[
        "host_profile"]["defines"]
    for path in [core / "src/gallium/include", core / "src/gallium/auxiliary",
                 core / "src/compiler", core / "src/compiler/nir",
                 ROOT / "third_party/libdrm-2.4.110"]:
        flags += ["-I", str(path)]
    flags += ["-D_GNU_SOURCE", "-DUTIL_ARCH_LITTLE_ENDIAN=1", "-DUTIL_ARCH_BIG_ENDIAN=0",
              "-DCHROME9_HAVE_LLVMPIPE", "-Wno-unused-parameter", "-include", "stddef.h",
              "-include", str(ROOT / "sdk/gallium/compat/host_glibc_c11.h")]
    units += [("mesa", path, flags) for path in sorted(MESA.glob("*.c"))
              if not path.stem.endswith(("_test", "_smoke"))]
    for kind, source, flags in units:
        compiled = kernel_view() if kind == "kernel" and source.name == "chrome9_fragment.c" else source
        command = list(map(str, ["clang", *flags, "-ferror-limit=1", "-fsyntax-only", compiled]))
        print("+", " ".join(command), flush=True)
        result = subprocess.run(command, text=True, capture_output=True)
        print(result.stdout + result.stderr, end="", flush=True)
        errors = [line for line in result.stderr.splitlines() if "error:" in line]
        records.append({"kind": kind, "source": str(source.relative_to(ROOT)),
                        "command": command, "exit": result.returncode,
                        "first_error": errors[0] if errors else None})
    dest = ROOT / "build/codex/chromeh6-dependencies.json"
    dest.parent.mkdir(parents=True, exist_ok=True)
    dest.write_text(json.dumps(records, indent=2) + "\n")
    blocked = [record for record in records if record["exit"]]
    print(f"Full stack compile probe: {len(records) - len(blocked)}/{len(records)} units compile; "
          f"{len(blocked)} blocked (details: {dest.relative_to(ROOT)})", flush=True)
    return bool(blocked)
