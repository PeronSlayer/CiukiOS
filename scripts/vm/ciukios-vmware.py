#!/usr/bin/env python3
"""Create a blank BIOS/IDE Workstation VM from a local ISO, without starting it."""
import argparse
from pathlib import Path
import re
import subprocess


def render(iso, directory):
    values = {'ISO': str(iso), 'DISK': str(directory / 'ciukios.vmdk'),
              'SERIAL': str(directory / 'serial.log')}
    # Keep VMX values literal. Do not invent a VMX escaping dialect. The
    # documented qualification accepts ordinary absolute Linux paths/spaces.
    if any(any(c in value for c in '"|\\') or any(ord(c) < 32 or ord(c) == 127 for c in value)
           for value in values.values()):
        raise ValueError('VMware paths must not contain quotes, pipes, backslashes or control characters')
    template = Path(__file__).with_name('ciukios-vmware.vmx.in').read_text(encoding='utf-8')
    return re.sub(r'@(ISO|DISK|SERIAL)@', lambda match: values[match[1]], template)


def create(iso, directory, disk_manager='vmware-vdiskmanager'):
    iso = Path(iso).resolve(strict=True)
    if not iso.is_file():
        raise ValueError('ISO must be an existing regular file')
    directory = Path(directory).absolute()
    if directory.exists() or directory.is_symlink():
        raise ValueError('VM directory already exists; choose a fresh destination')
    text = render(iso, directory)
    directory.mkdir(parents=True, exist_ok=False)
    # argv, never shell text: ISO/destination paths may contain shell syntax.
    subprocess.run([disk_manager, '-c', '-s', '4GB', '-a', 'ide', '-t', '0',
                    str(directory / 'ciukios.vmdk')], check=True)
    vmx = directory / 'ciukios.vmx'
    with vmx.open('x', encoding='utf-8') as stream:
        stream.write(text)
    return vmx


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('iso', type=Path)
    parser.add_argument('directory', type=Path)
    parser.add_argument('--disk-manager', default='vmware-vdiskmanager')
    options = parser.parse_args()
    try:
        vmx = create(options.iso, options.directory, options.disk_manager)
    except (OSError, ValueError, subprocess.SubprocessError) as error:
        parser.exit(1, str(error) + '\n')
    print(vmx)
    print('VM created, not started. COM1: ' + str(vmx.parent / 'serial.log'))


if __name__ == '__main__':
    main()
