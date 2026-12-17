"""fx-batchpause: isolated acceptance fixture, never part of acc-t23 yet."""
from pathlib import Path
import subprocess
import runner_lifetime as lifetime


def stage(host, image, overlay, directory, root):
    import dos_games
    folder = Path(directory) / 'batchpause'
    folder.mkdir(parents=True, exist_ok=True)
    program = folder / 'BPSTEP.COM'
    lifetime.run(['nasm', '-f', 'bin', str(Path(root) / 'tests/suites/fixtures/batchpause/bpstep.asm'),
                    '-o', str(program)], check=True)
    # The launcher executes this batch in the session shell. No COMMAND /C.
    batch = (b'@ECHO OFF\r\nD:\r\nCD \\SYSTEM\\MEDIA\\BPAUSE\r\n'
             b'BPSTEP.COM P\r\nPAUSE\r\nBPSTEP.COM C\r\n')
    files = {'/SYSTEM/MEDIA/BPAUSE/BPSTEP.COM': program.read_bytes(),
             '/SYSTEM/MEDIA/BPAUSE/G20RUN.BAT': batch,
             '/Windows/Start Menu/Programs/Games/Trial.lnk':
                 dos_games.shortcut({'name': 'Batch Pause Proof', 'target': 'BPAUSE'}, 'single')}
    offset, size = dos_games.partition(image)
    with host.export_writable(overlay, directory, offset, size) as volume:
        records = dos_games.copy_files(volume, files, directory)
    return {'files': records}
