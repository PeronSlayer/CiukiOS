"""Authored process-creation fixtures of the installer CD (fx-inst-acceptance).

compat.exe, compatchild.exe (tests/win32/fixtures/installers), a DOS .EXE
that exits with code 3, a DOS batch file and the Win16 setup winexec16.exe
(tests/host/win16/apps, Open Watcom 1.9) make the `COMPAT` and `WIN16`
folders of scripts/test/iso_fixtures.py `installer_files`; the host twin
(tests/host/win32/installers/test_installer_media.py) runs the Win32 part on
the H1 adapter from the same bytes. No commercial bytes.
"""
# SPDX-License-Identifier: MIT
from pathlib import Path
import struct
import sys

ROOT = Path(__file__).resolve().parents[2]
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))
from scripts.win32 import installer_fixture

SOURCES = ROOT / 'tests/win32/fixtures/installers'
IMPORTS = {'ShellExecuteA': 'shell32', 'PostQuitMessage': 'user32', 'GetMessageA': 'user32', 'GetDesktopWindow': 'user32',
           'SetTimer': 'user32'}

# "MOV AX,4C03h / INT 21h": a DOS program that exits with code 3 (INT 21h AH=4Ch).
DOS_CODE = bytes.fromhex('b8034ccd21')
BATCH = b'@ECHO ok>%1\r\n'
# The batch of the Win16 setup: a Win16 task has no current directory of its own to hand over
# (no lpCurrentDirectory, Windows 3.1 WinExec), so the batch names its output itself. The DOS
# session sees the host C: as D: (apps/desktop/win32_launch.c dos_guest_drive, DFV2).
WIN16_BATCH = b'@ECHO ok>D:\\WINDOWS\\TEMP\\W16BAT.TXT\r\n'

# PIPE.EXE (fx-dosfromwin part 6 (d)): reads up to 32 bytes from standard input (INT 21h AH=3Fh,
# handle 0), writes "got:" and what it read to standard output (AH=40h, handle 1) and exits with
# code 5 (9 when a DOS call failed). Assembled with NASM 2.16 from:
#   push cs / pop ds / mov ah,3Fh / xor bx,bx / mov cx,32 / mov dx,80h / int 21h / jc fail /
#   mov si,ax / mov ah,40h / mov bx,1 / mov cx,4 / mov dx,prefix / int 21h / jc fail /
#   mov ah,40h / mov bx,1 / mov cx,si / mov dx,80h / int 21h / jc fail / mov ax,4C05h / int 21h /
#   fail: mov ax,4C09h / int 21h / prefix: db "got:"          (the buffer at 80h is extra memory)
DOS_PIPE_CODE = bytes.fromhex('0e1fb43f31dbb92000ba8000cd21722489c6b440bb0100b90400ba3900cd217213'
                              'b440bb010089f1ba8000cd217205b8054ccd21b8094ccd21') + b'got:'


def dos_program(code, extra_paragraphs=0x10, stack=0x100):
    """A minimal MZ executable as a DOS linker writes it: a 512-byte header (a file
    shorter than the 64-byte IMAGE_DOS_HEADER is not an MZ image at all, Wine
    server/mapping.c get_image_params), no relocations, SS:SP = 0000:<stack> inside
    the extra paragraphs it asks for, e_lfanew 0 (no extended header)."""
    header = 512
    size = header + len(code)
    fields = struct.pack('<2s13H', b'MZ', size % 512, (size + 511) // 512, 0, header // 16, extra_paragraphs, 0xffff,
                         0, stack, 0, 0, 0, 0x1c, 0)
    return fields.ljust(header, b'\0') + code


def dos_exit3():
    return dos_program(DOS_CODE)


def dos_pipe():
    """The code is 61 bytes and the stack sits at 0000:0200: 0x30 extra paragraphs cover both."""
    return dos_program(DOS_PIPE_CODE, 0x30, 0x200)


def build(out):
    """The authored PEs and the DOS files in `out`; returns {name: bytes} of each."""
    out = Path(out)
    out.mkdir(parents=True, exist_ok=True)
    launcher = installer_fixture.authored_pe(out, 'compat.exe', SOURCES / 'compat.c', IMPORTS)
    child = installer_fixture.authored_pe(out, 'compatchild.exe', SOURCES / 'compatchild.c', IMPORTS)
    return {'compat.exe': launcher.read_bytes(), 'compatchild.exe': child.read_bytes(),
            'exit3.exe': dos_exit3(), 'setupb.bat': BATCH, 'pipe.exe': dos_pipe(), 'setupw.bat': WIN16_BATCH}


def win16(out):
    """winexec16.exe (Open Watcom 1.9 Win16, the pinned toolchain of tests/host/win16)."""
    from tests.host.win16 import app_fixtures
    tools = app_fixtures.watcom()
    if tools is None:
        raise FileNotFoundError('Open Watcom 1.9 installer absent (build/downloads/openwatcom/open-watcom-c-linux-1.9 in this '
                                'tree or the main tree): the installer CD needs it for WIN16\\WINEXEC.EXE')
    return app_fixtures.build_app(tools, 'winexec16').read_bytes()


# The WIN16 folder: what acc-installer-win16-winexec-pe/-bat start from the CD (WINEXEC.EXE) and what it
# needs there (CHILD16.EXE, the PE it WinExecs; SETUPW.BAT, the batch of `WINEXEC.EXE bat`).
WIN16_FOLDER = ('WIN16/CHILD16.EXE', 'WIN16/SETUPW.BAT', 'WIN16/WINEXEC.EXE')


def medium_files(scratch, win16_required=True):
    """The COMPAT and WIN16 folders of the installer CD.

    fx-betacases round 2: WIN16/WINEXEC.EXE is required. Before, a CD without
    it was mastered silently when Open Watcom was not found, and both Win16
    cases could only fail at the Run box; now the CD is not mastered at all and
    the error names the missing toolchain (FileNotFoundError). Only the H1 host
    twins of the Win32 families, which never start the Win16 program, pass
    win16_required=False and keep running without Open Watcom."""
    built = build(Path(scratch) / 'compat')
    child = built['compatchild.exe']
    files = {'COMPAT/COMPAT.EXE': built['compat.exe'], 'COMPAT/CHILD2.EXE': child,
             'COMPAT/EXIT3.EXE': built['exit3.exe'], 'COMPAT/SETUPB.BAT': built['setupb.bat'], 'COMPAT/PIPE.EXE': built['pipe.exe'],
             'COMPAT/SUB/CHILD.EXE': child, 'COMPAT/SUB/SETUP.EXE': child, 'COMPAT/SUB/GUICHILD.EXE': child,
             'WIN16/CHILD16.EXE': child, 'WIN16/SETUPW.BAT': built['setupw.bat']}
    try:
        files['WIN16/WINEXEC.EXE'] = win16(scratch)
    except FileNotFoundError:
        if win16_required:
            raise
    return files
