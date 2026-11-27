"""Independent pixel oracle and complete authored indexed DirectDraw cases."""
import hashlib


def logical_pixels(width, height, cycled=False):
    background, sprite = ((0, 0, 255), (255, 255, 0)) if cycled else ((255, 0, 0), (0, 255, 0))
    pixels = bytearray(bytes(background) * width * height)
    for y in range(16, 48):
        for x in range(16, 80):
            if ((x-16)//8 + (y-16)//8) % 2:
                at = (y*width+x)*3
                pixels[at:at+3] = bytes(sprite)
    return bytes(pixels)


def checkpoint(width, height, cycled, native_width, native_height):
    # Infer only integer scale/centering from scanout geometry, never colours.
    # Both 640x400 and 640x480 can carry 320x200 on supported adapters.
    scale = min(3, native_width//width, native_height//height)
    if scale < 1 or native_width > 2048 or native_height > 2048:
        raise ValueError('indexed DirectDraw scanout cannot contain the workload')
    source = logical_pixels(width, height, cycled)
    region = [(native_width-width*scale)//2, (native_height-height*scale)//2, 96*scale, 64*scale]
    pixels = b''.join(b''.join(source[(y*width+x)*3:(y*width+x+1)*3]*scale for x in range(96))*scale
                      for y in range(64))
    return {'region': region, 'sha256': hashlib.sha256(pixels).hexdigest()}


def screen(width, height, cycled):
    return {'desktop': False, 'indexed_ddraw': {'width': width, 'height': height, 'cycled': bool(cycled)}}


def acceptance_case(width):
    height = 200 if width == 320 else 480
    log = r'^\[user \d+\] \[dd8\] '
    steps = [
        {'template': 'boot', 'prefix': 'b1', 'check': 'boot', 'settle': 10},
        {'name': 'desktop-before', 'screen': {'geometry': [1024, 768], 'desktop': True},
         'actions': [{'mouse': {'dx': 1000, 'dy': 700}}]},
        {'name': 'run-open', 'actions': [{'keys': 'meta_l+r'}], 'settle': 1},
        {'name': 'run-command', 'actions': [{'text': r'C:\System\Win32\Fixtures\indexed-ddraw.exe --'+str(width)}, {'keys': 'ret'}]},
        {'name': 'start', 'timeout': 60,
         'wait': r'^\[win32\] start pid=(?P<dd8_pid>\d+) exe=\S*[Ii][Nn][Dd][Ee][Xx][Ee][Dd]-[Dd][Dd][Rr][Aa][Ww]\.[Ee][Xx][Ee] '},
        {'name': 'initial', 'wait': log+'initial round=0$', 'settle': 1, 'screen': screen(width, height, False)},
        {'name': 'cycle-key', 'actions': [{'keys': 'spc'}]},
        {'name': 'cycled', 'wait': log+'cycled round=0$', 'settle': 1, 'screen': screen(width, height, True)},
    ]
    for round in range(1, 11):
        steps.extend([
            {'name': f'leave-{round}', 'actions': [{'keys': 'alt+tab'}]},
            {'name': f'lost-{round}', 'wait': log+f'lost round={round}$', 'timeout': 30, 'settle': 1,
             'screen': {'geometry': [1024, 768], 'desktop': True}},
            {'name': f'return-{round}', 'actions': [{'keys': 'alt+tab'}]},
            {'name': f'restored-{round}', 'wait': log+f'restored round={round}$', 'timeout': 30, 'settle': 1,
             'screen': screen(width, height, True)},
        ])
    steps.extend([
        {'name': 'quit', 'actions': [{'keys': 'esc'}]},
        {'name': 'done', 'wait': log+'done round=10$', 'timeout': 30},
        {'name': 'exit', 'wait': r'^\[win32\] exit pid=<<dd8_pid>> code=00000000(?: |$)', 'timeout': 30, 'settle': 2,
         'screen': {'geometry': [1024, 768], 'desktop': True}},
        {'name': 'input-open', 'actions': [{'keys': 'meta_l+r'}]},
        {'name': 'input-command', 'settle': 1,
         'actions': [{'text': r'C:\WINDOWS\CDPLAYER.EXE'}, {'keys': 'ret'}]},
        {'name': 'input-start', 'wait': r'^\[win32\] start pid=(?P<input_pid>\d+) exe=\S*[Cc][Dd][Pp][Ll][Aa][Yy][Ee][Rr]\.[Ee][Xx][Ee] ', 'timeout': 60},
        {'name': 'input-window', 'wait': r'^\[user \d+\] \[desktop\] focus pid=<<input_pid>> window=\d+ titled=1 internal=0 app=\S+$',
         'timeout': 30, 'actions': [{'keys': 'alt+f4'}]},
        {'name': 'input-exit', 'wait': r'^\[win32\] exit pid=<<input_pid>> code=00000000(?: |$)', 'timeout': 30,
         'settle': 2, 'screen': {'geometry': [1024, 768], 'desktop': True}},
    ])
    return {'kind': 'acceptance', 'probe': 'acceptance', 'profile': 'qemu-t23',
            'expected': {'evidence_kind': 'acceptance'}, 'id': f'acc-indexed-ddraw-{width}', 'item': 2,
            'title': f'Authored DirectDraw {width}x{height}x8: palette cycle, keyed blit/flip, ten loss/Restore/re-upload focus round trips and desktop input',
            'timeout': 900, 'forbid': [log+'FAIL ', r'^\[user \d+\] \[desktop\] notify icon=error '],
            'steps': steps}
