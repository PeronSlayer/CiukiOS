#!/usr/bin/env python3
"""Sequential ASan/UBSan production Setup tests, no image or guest build."""
# SPDX-License-Identifier: MIT
import hashlib
import importlib.util
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
ROOT = Path(__file__).resolve().parents[3]
sys.dont_write_bytecode = True
SOURCES = [*(f"apps/setup/{n}.c" for n in ("app", "pages", "hw", "catalog", "text", "view", "inf", "rescue", "native", "media", "setup_info", "report_link",
                                          "accounts")),
           # sec-user-02: the account service's own seed/state/store codecs and POSIX store binding
           *(f"apps/accounts/{n}.c" for n in ("crypto", "codec", "bootstrap", "persist", "storage_posix")), "src/kernel/lib/sha256.c",
           # fx-bc-st2: System Recovery and the Registry Checker engine it imports into
           "apps/setup/recovery.c", "apps/sysrecovery/recovery_offline.c", "apps/sysrecovery/recovery_set.c", "apps/sysrecovery/recovery_store.c",
           "sdk/libsetup/fake/fake.c", "src/kernel/lib/tzrule.c", "apps/hwreport/report.c", "apps/hwreport/textlink.c", "apps/hwreport/bundle.c", "apps/hwreport/scrub.c", "apps/hwreport/archive.c",
           # fx-testerlogs: the rescue test reads CIUKILOG.ZIP back with the XF-6 reader
           *(f"sdk/libzip/{n}" for n in sorted(p.name for p in (ROOT/"sdk/libzip").glob("*.c"))), "tests/host/setup/setup_test.c", "tests/host/setup/native_test.c", "tests/host/setup/link_test.c",
           *(f"apps/libdeskui/{n}.c" for n in ("draw", "widgets", "list", "menu", "dialog", "controls", "commdlg", "textarea", "icons", "icon_map", "iconx", "fileicon")),
           *(f"apps/desktop/{n}.c" for n in ("theme", "settings", "compositor", "sounds"))]
def main():
    with tempfile.TemporaryDirectory(prefix="ciuki-setup-") as temp:
        folder=Path(temp)
        spec=importlib.util.spec_from_file_location("portrait",ROOT/"apps/desktop/convert_portrait.py")
        module=importlib.util.module_from_spec(spec);spec.loader.exec_module(module)
        portrait=folder/"portrait.xrgb";portrait.write_bytes(module.convert(ROOT/"assets/brand/ciuki-logo.png"))
        binary=folder/"setup-test"
        # fx-bc-st2: the Registry Checker engine and libreg host build, as
        # tests/host/test_sysrecovery.py compiles them (kernel ABI macros).
        engine=[]
        (folder/"include").mkdir()
        (folder/"include/ciuki").symlink_to(ROOT/"sdk/sysroot-overlay/include/ciuki",target_is_directory=True)
        for i,source in enumerate(["apps/sysrecovery/regcheck.c",*(f"sdk/libreg/{n}.c" for n in ("registry","storage","hardware","transport"))]):
            obj=folder/f"engine{i}.o";engine.append(str(obj))
            subprocess.run(["clang","-std=c17","-O1","-g","-Wall","-Wextra","-Werror","-Wno-macro-redefined",
                            ("-fsanitize=undefined" if "--ubsan" in sys.argv else "-fsanitize=address,undefined"),"-fno-sanitize-recover=undefined",
                            "-ffunction-sections","-fdata-sections","-I",str(folder/"include"),
                            "-I",str(ROOT/"src/kernel/include"),"-c",str(ROOT/source),"-o",str(obj)],check=True)
        # Keep the historical visual fixture identity independent of production config.
        subprocess.run(["clang",'-DCIUKI_HUMAN_NAME="CiukiOS 1.0 Beta"',"-std=c17","-O1","-g","-Wall","-Wextra","-Werror","-D_POSIX_C_SOURCE=200809L",
                        ("-fsanitize=undefined" if "--ubsan" in sys.argv else "-fsanitize=address,undefined"),"-fno-sanitize-recover=undefined","-ffunction-sections","-fdata-sections","-Wl,--gc-sections", "-Wl,--wrap=malloc,--wrap=calloc,--wrap=waitpid","-DUSE_FILE32API",
                        f'-DST_NATIVE_ROOT="{temp}"', "-idirafter",str(ROOT/"sdk/sysroot-overlay/include"),
                        "-I",str(ROOT/"src/kernel/include"),"-I",str(ROOT/"sdk/libsetup/include"),
                        *(str(ROOT/s) for s in SOURCES),*engine,"-o",str(binary)],check=True)
        names=[line.split()[-1] for line in subprocess.check_output(["nm","-g","--defined-only",str(binary)],text=True).splitlines() if line.split()]
        assert len(names)==len(set(names)), "duplicate exported symbol"
        # fx-l10n: the Italian frames read the compiled catalogs.
        subprocess.run(["python3","-B",str(ROOT/"scripts/l10n.py"),"compile","--out",str(folder/"locale")],check=True,stdout=subprocess.DEVNULL)
        subprocess.run([str(binary),str(portrait),str(folder), *([flag for flag in ("--reportdest", "--source-lookup") if flag in sys.argv])],check=True,env=dict(os.environ,CIUKI_LOCALE_DIR=str(folder/"locale")))
        if "--source-lookup" in sys.argv:
            sys.path.insert(0,str(ROOT/"scripts/test"))
            import setup_cd
            frame=(folder/"source-welcome.frame").read_bytes()
            rgb=b"".join(bytes((frame[i+2],frame[i+1],frame[i])) for i in range(0,len(frame),4))
            shot=folder/"welcome.ppm";shot.write_bytes(b"P6\n640 480\n255\n"+rgb)
            reference=ROOT/setup_cd.REFERENCE
            if "--record-welcome-reference" in sys.argv:
                import base64
                box=[214,68,376,22]
                reference.parent.mkdir(parents=True,exist_ok=True)
                reference.write_text(json.dumps({"text":"Welcome to CiukiOS Setup","box":box,
                    "mask":base64.b64encode(setup_cd.screen_mask(640,480,rgb,box)).decode()},indent=2)+"\n")
            observation=setup_cd.observe_screen(shot,{"reference":setup_cd.REFERENCE},ROOT,lambda p:(640,480,rgb))
            assert not observation['failures'],observation
            print("PASS Setup source lookup, native file adapter and Welcome text reference (ASan/UBSan)")
            return
        review_spec=importlib.util.spec_from_file_location("setup_frame_review",ROOT/"tests/host/desktop/frame_review.py")
        review=importlib.util.module_from_spec(review_spec);review_spec.loader.exec_module(review)
        for frame in folder.glob("*.frame"): review.capture("setup-"+frame.stem,frame.read_bytes(),640,480)
        actual={p.stem:hashlib.sha256(p.read_bytes()).hexdigest() for p in sorted(folder.glob("*.frame"))}
        gold=ROOT/"tests/host/setup/goldens.json"
        if "--reportdest" in sys.argv: gold=ROOT/"tests/host/setup/reportdest-goldens.json"
        if "--record" in sys.argv: gold.write_text(json.dumps(actual,indent=2,sort_keys=True)+"\n")
        else:
            expected=json.loads(gold.read_text())
            assert actual==expected, f"Setup render mismatch: {actual}"
        print(f"PASS Setup: {len(actual)} 640x480 frame goldens; " + ("UBSan only" if "--ubsan" in sys.argv else ("ASan/UBSan, leak detection disabled by caller" if "detect_leaks=0" in os.environ.get("ASAN_OPTIONS", "") else "ASan/UBSan, leak detection enabled")))
if __name__=="__main__":main()
