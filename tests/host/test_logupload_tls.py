"""Focused TLS gates without a browser build, sockets, H1 or a guest image."""
# SPDX-License-Identifier: MIT
import importlib.util
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

ROOT=Path(__file__).resolve().parents[2]


def module(name,path):
    spec=importlib.util.spec_from_file_location(name,path)
    result=importlib.util.module_from_spec(spec)
    spec.loader.exec_module(result)
    return result


class LogUploadTLS(unittest.TestCase):
    def test_existing_tls_port(self):
        parent=ROOT / "build/host"
        parent.mkdir(parents=True,exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="logupload-tls-",dir=parent) as tmp:
            folder=Path(tmp);prefix=folder / "prefix"
            (prefix / "lib").mkdir(parents=True)
            shutil.copytree(ROOT / "third_party/bearssl/inc",prefix / "include")
            ns=module("logupload_tls_build",ROOT / "sdk/netsurf/build.py")
            supplied=os.environ.get("CIUKI_LOGUPLOAD_BEARSSL")
            if supplied:
                # Optional existing host archive, read-only; no target or image.
                (prefix / "lib/libbearssl.a").symlink_to(Path(supplied).resolve())
            else:
                ns.bearssl(folder / "bearssl",prefix,shutil.which("clang"),os.environ,ns.flags(folder))
            ns.anchors(folder,prefix,folder / "anchors.h",os.environ)
            fixtures=module("logupload_tls_fixtures",ROOT / "tests/host/netsurf/test_network.py")
            fixtures.certificates(folder)
            fixtures.openssl("x509","-in",folder / "valid.pem","-out",folder / "identity-cert.pem")
            (folder / "identity.pem").write_bytes((folder / "identity-cert.pem").read_bytes() +
                                                  (folder / "valid.key").read_bytes())
            flags=["clang","-std=c17","-O1","-g","-Wall","-Wextra","-Werror","-D_DEFAULT_SOURCE","-DCIUKI_HOST",
                   "-fsanitize=address,undefined","-fno-sanitize-recover=undefined",
                   "-I"+str(ROOT),"-I"+str(prefix / "include"),"-I"+str(folder)]
            for name,sources,extra,args in (
                ("verify",["tests/host/logupload_tls_test.c"],[],[str(folder)]),
                ("limits",["tests/host/netsurf/tls_limits_test.c"],[],[]),
                ("entropy",["tests/host/netsurf/tls_entropy_test.c","sdk/netsurf/port/tls.c"],
                 ["-Wl,--wrap=clock_gettime,--wrap=getentropy,--wrap=br_ssl_engine_inject_entropy,--wrap=br_ssl_client_reset"],[]),
            ):
                binary=folder / name
                subprocess.run([*flags,*(str(ROOT / s) for s in sources),*extra,str(prefix / "lib/libbearssl.a"),"-o",str(binary)],check=True)
                subprocess.run([binary,*args],check=True,timeout=30)


if __name__=="__main__":
    unittest.main()
