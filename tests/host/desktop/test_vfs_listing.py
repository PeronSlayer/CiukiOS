"""Production VFS cost/metadata contract using the target dirent extension."""
# SPDX-License-Identifier: MIT
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]


class VfsListingTests(unittest.TestCase):
    def test_directory_metadata_without_stat_or_sniff(self):
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="vfs-listing-", dir=parent) as tmp:
            folder = Path(tmp)
            # The target overlay exposes these fields. Keep libc's host DIR
            # outside this seam so its implementation cannot hide a stat call.
            # Use the actual target record without importing its unrelated
            # POSIX macros into a host translation unit.
            abi = (ROOT / 'src/kernel/include/ciuki/abi.h').read_text()
            start = abi.index('struct ciuki_dirent {')
            record = abi[start:abi.index('\n};', start)+3].replace('struct ciuki_dirent', 'struct dirent', 1)
            # fx-ntfswrite round 4: the listing also maps the NTFS compressed/encrypted
            # entry flags to the Win32 attribute bits, so every dirent flag and those
            # two attribute values come from the same target header. fx-ntfsbeta
            # round 2 (25273361b) added the reparse-point entry flag to the listing.
            view_flag = '\n'.join(line for line in abi.splitlines()
                                  if line.startswith(('#define CIUKI_DIRENT_VIEW ', '#define CIUKI_DIRENT_COMPRESSED ',
                                                      '#define CIUKI_DIRENT_ENCRYPTED ', '#define CIUKI_DIRENT_REPARSE ',
                                                      '#define CIUKI_ATTR_COMPRESSED ', '#define CIUKI_ATTR_ENCRYPTED ')))
            self.assertEqual(view_flag.count('#define'), 6)
            (folder / "dirent.h").write_text("""
#ifndef TEST_DIRENT_H
#define TEST_DIRENT_H
#include <stdint.h>
""" + view_flag + '\n' + record + """
#define CIUKI_DIRENT_METADATA 1
#define DT_REG 8
#define DT_DIR 4
typedef struct { unsigned at; } DIR;
#define opendir test_opendir
#define readdir test_readdir
#define closedir test_closedir
DIR *test_opendir(const char *);
struct dirent *test_readdir(DIR *);
int test_closedir(DIR *);
#endif
""")
            binary = folder / "listing"
            env = dict(os.environ, TMPDIR=tmp, ASAN_OPTIONS="detect_leaks=0")
            subprocess.run(["clang", "-std=c17", "-O1", "-g", "-Wall", "-Wextra", "-Werror",
                            "-fsanitize=address,undefined", "-I", str(folder),
                            "-I", str(ROOT / "src/kernel/include"),
                            str(ROOT / "tests/host/desktop/vfs_listing_test.c"),
                            str(ROOT / "apps/files/model.c"), str(ROOT / "apps/files/smb_client.c"),  # fx-bc-nw1 network VFS
                            "-o", str(binary)], check=True, env=env)
            subprocess.run([str(binary)], check=True, env=env)
