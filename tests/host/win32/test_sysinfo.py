"""fx-gtasysinfo: XP NtQuerySystemInformation, linked against the production
NTDLL service (sdk/win32/ntdll/sysinfo.c)."""
# SPDX-License-Identifier: LGPL-2.1-or-later
import os
from pathlib import Path
import subprocess
import unittest
ROOT=Path(__file__).resolve().parents[3]
class SystemInformationTests(unittest.TestCase):
    def test_xp_system_information_classes(self):
        out=ROOT/'build/host/win32/sysinfo';out.mkdir(parents=True,exist_ok=True)
        binary=out/'sysinfo-test'
        subprocess.run(['clang','-std=c17','-DW32_HOST_MODEL','-O1','-g','-Wall','-Wextra','-Werror',
            '-ffunction-sections','-fdata-sections','-Wl,--gc-sections',
            '-fsanitize=address,undefined','-fno-sanitize-recover=all','-pthread',
            '-I'+str(ROOT/'sdk/win32/include'),'-I'+str(ROOT/'src/kernel/include'),
            str(ROOT/'tests/host/win32/sysinfo_test.c'),str(ROOT/'sdk/win32/ntdll/sysinfo.c'),
            str(ROOT/'sdk/win32/ntdll/native.c'),str(ROOT/'sdk/win32/ntdll/timezone.c'),str(ROOT/'sdk/win32/ntdll/seh_try.c'),
            str(ROOT/'sdk/win32/ntdll/exception.c'),'-o',str(binary)],check=True)
        r=subprocess.run([binary],capture_output=True,text=True,timeout=120,
            env=dict(os.environ,ASAN_OPTIONS='detect_leaks=0:detect_stack_use_after_return=0'))
        self.assertEqual(r.returncode,0,r.stdout+r.stderr)
        for marker in ('fixed classes 0 1 2 8 21 23 28 35 37 58 62 63','class 3 time of day',
                       'class 11 RTL_PROCESS_MODULES','class 5 SYSTEM_PROCESS_INFORMATION',
                       'class 57 SYSTEM_EXTENDED_PROCESS_INFORMATION','statuses:','protect records:',
                       'probe-then-allocate:','PASS fx-gtasysinfo NtQuerySystemInformation',
                       # fx-w32user: the classes fx-gtasysinfo left open.
                       'PASS fx-w32user class 16 SystemHandleInformation','PASS fx-w32user class 64 SystemExtendedHandleInformation',
                       'PASS fx-w32user class 44 SystemCurrentTimeZoneInformation',
                       'PASS fx-w32user NtQueryInformationProcess class 3 VmCounters'):
            self.assertIn(marker,r.stdout)
if __name__=='__main__':unittest.main()
