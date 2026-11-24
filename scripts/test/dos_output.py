"""Bounded post-publication DOS audio evidence; no waveform hashes or dumps."""
import array
import os
import re
import struct
import sys
import threading

RECORD = re.compile(r'^\[dos-output\] vm=(\d+) gen=(\d+) path=(pcm|opl|sink) frames=(\d+) energy=(\d+),(\d+) nonzero=(\d+),(\d+) rate=(\d+) starved=(\d+) fifo=(\d+) halts=(\d+)$')
MIN_SECONDS = 20
# qemu-t23 uses a fixed icount shift: img24 Duke delivered only 17 s of
# publication in 180 host seconds. Allow the measured ~212 s plus margin;
# duration/freshness gates still require actual audio, with a fixed deadline.
# See docs/validation/fx-26-dukeaudio.md.
PLAY_TIMEOUT = 300


def assess(lines, vm, generation, audio, *, end_time=None):
    paths = {p: [] for p in ('pcm', 'opl', 'sink')}
    failures, measurements = [], {}
    last_at = {}
    for line in lines:
        at=line.get('t') if isinstance(line,dict) else None
        m = RECORD.fullmatch(line['text'] if isinstance(line,dict) else line)
        if m and (int(m[1]), int(m[2])) == (vm, generation):
            paths[m[3]].append(tuple(map(int, m.groups()[3:])))
            last_at[m[3]]=at
    required = ['sink'] + (['pcm'] if audio in ('digital', 'both') else []) + (['opl'] if audio in ('opl', 'both') else [])
    for path in required:
        rows = paths[path]
        if end_time is not None and (last_at.get(path) is None or not -.1 <= end_time-last_at[path] <= 3):
            failures.append(path + ': no fresh snapshot at gameplay end')
        if len(rows) < 3:
            failures.append(path + ': missing sustained publication snapshots'); continue
        if any(any(b[i] < a[i] for i in range(9) if i != 5) or a[5] != b[5]
               for a, b in zip(rows, rows[1:])):
            failures.append(path + ': reset/rate change in gameplay'); continue
        progress=sum(b[0]>a[0] for a,b in zip(rows,rows[1:]))
        if progress*4 < (len(rows)-1)*3 or rows[-1][0]==rows[-2][0]:
            failures.append(path + ': publication stalled during gameplay')
        a, b = rows[0], rows[-1]
        delta = [y-x for x, y in zip(a, b)]
        frames, rate = delta[0], b[5]
        energy, nz = delta[1:3], delta[3:5]
        if rate not in (44100, 48000) or frames < rate * MIN_SECONDS:
            failures.append(path + ': less than 20 seconds delivered')
        # Effects can be sparse; require both routed channels and finite energy.
        # OPL music must continue, rather than satisfying a single key-on.
        for c in (0, 1):
            if energy[c] < frames * 16 or nz[c] < max(1, frames // (10 if path == 'opl' else 1000)):
                failures.append(path + ': silent/low-energy channel ' + str(c))
        if delta[6] > frames // 100 or delta[7] or delta[8]:
            failures.append(path + ': starvation/FIFO/halt during gameplay')
        measurements[path] = {'frames': frames, 'rate': rate, 'energy': energy, 'nonzero': nz,
                              'starved': delta[6], 'fifo': delta[7], 'halts': delta[8], 'last_snapshot_at': last_at.get(path)}
    return {'status': 'fail' if failures else 'pass', 'failures': failures, 'paths': measurements, 'gameplay_end': end_time}


def window_ready(output, audio):
    """Duration and endpoint gate only; assess() still judges all audio faults.

    A host-time sleep cannot certify QEMU virtual-time PCM. Wait for actual
    publication progress and a final snapshot, even after enough sink bytes.
    """
    required = ['sink'] + (['pcm'] if audio in ('digital', 'both') else []) + (['opl'] if audio in ('opl', 'both') else [])
    end = output['gameplay_end']
    for path in required:
        row = output['paths'].get(path)
        if (not row or row['rate'] not in (44100, 48000) or row['frames'] < row['rate'] * MIN_SECONDS
            or end is None or row['last_snapshot_at'] is None or not -.1 <= end-row['last_snapshot_at'] <= 3):
            return False
    return True


def window_notes(lines, vm, generation, audio, *, end_time=None):
    """Why window_ready() is still false at the play deadline (fx-accdos).

    Per required path: the snapshots in the play window, the widest gap
    between two of them and the age of the last one. The guest publishes a
    snapshot a second on the serial wire; acc-t23 timed out on a 60 s
    cadence (fx-t23logs D2 applied to the wire) behind a generic message.
    """
    required = ['sink'] + (['pcm'] if audio in ('digital', 'both') else []) + (['opl'] if audio in ('opl', 'both') else [])
    times = {p: [] for p in required}
    for line in lines:
        m = RECORD.fullmatch(line['text'] if isinstance(line, dict) else line)
        if m and (int(m[1]), int(m[2])) == (vm, generation) and m[3] in times:
            times[m[3]].append(line.get('t') if isinstance(line, dict) else None)
    notes = []
    for path in required:
        seen = times[path]
        if not seen:
            notes.append(path + ': no snapshot'); continue
        stamped = [t for t in seen if t is not None]
        note = '%s: %d snapshot%s' % (path, len(seen), '' if len(seen) == 1 else 's')
        if len(stamped) > 1:
            note += ', widest gap %.1f s' % max(b - a for a, b in zip(stamped, stamped[1:]))
        if stamped and end_time is not None:
            note += ', last %.1f s old' % (end_time - stamped[-1])
        notes.append(note)
    return notes


def waveform(data, rate=48000, continuous=False):
    """Actual QEMU sink samples during play, with one-second energy windows."""
    if rate != 48000 or len(data) > 48000*4*35 or len(data)%4:
        return {'status':'fail','failures':['invalid PCM capture bounds/alignment'],'frames':0,'rate':rate,'one_second_energy':[]}
    samples = array.array('h', data)
    if sys.byteorder != 'little': samples.byteswap()
    frames = len(samples)//2
    failures, windows = [], []
    if frames < rate*MIN_SECONDS: failures.append('less than 20 seconds captured')
    for start in range(0, frames-rate+1, rate):
        energy = [sum(v*v for v in samples[2*start+c:2*(start+rate):2]) for c in (0, 1)]
        windows.append(energy)
    for c in (0, 1):
        active=sum(e[c] >= rate*16 for e in windows)
        if continuous and active*4 < len(windows)*3:
            failures.append('music absent in sustained sink windows on channel '+str(c))
        if active < 2:
            failures.append('sink silent/low-energy channel ' + str(c))
    return {'status': 'fail' if failures else 'pass', 'failures': failures,
            'frames': frames, 'rate': rate, 'one_second_energy': windows}


class Capture:
    """Drain QEMU's WAV FIFO throughout boot; keep only the play window.

    The fixed QEMU PCM16 stereo header is checked, then discarded. Storage
    is at most 35 seconds (6.72 MB), even if gameplay or teardown hangs.
    No audio file is created. The reader stays active during blocking QMP.
    """
    LIMIT = 48000 * 4 * 35

    def __init__(self, path):
        self.path = path
        os.mkfifo(path, 0o600)
        self.fd = os.open(path, os.O_RDWR | os.O_NONBLOCK)
        self.lock = threading.Lock()
        self.stop = threading.Event()
        self.header = bytearray(); self.data = bytearray()
        self.active = False; self.error = None; self.tail = b''
        self.discarded_frames = 0
        self.thread = threading.Thread(target=self._read, daemon=True)
        self.thread.start()

    def _read(self):
        try:
            while not self.stop.is_set():
                try: chunk = os.read(self.fd, 65536)
                except BlockingIOError:
                    self.stop.wait(.005); continue
                if not chunk:
                    self.stop.wait(.005); continue
                with self.lock:
                    if len(self.header) < 44:
                        n = min(44-len(self.header), len(chunk))
                        self.header.extend(chunk[:n]); chunk = chunk[n:]
                        if len(self.header) == 44:
                            h = self.header
                            if (h[:4] != b'RIFF' or h[8:16] != b'WAVEfmt ' or h[36:40] != b'data'
                                or struct.unpack_from('<HHI', h, 20) != (1, 2, 48000)
                                or struct.unpack_from('<H', h, 34)[0] != 16):
                                self.error = 'unexpected QEMU PCM16 stereo WAV header'
                    chunk=self.tail+chunk
                    aligned=len(chunk)//4*4
                    chunk,self.tail=chunk[:aligned],chunk[aligned:]
                    if self.active:
                        # Inputs (including Shadow Warrior's documented pause)
                        # can make play longer than 35 seconds. Measure the
                        # first bounded window, then keep draining the sink.
                        # The runner's deadline still rejects a hung step.
                        keep = min(len(chunk), max(0, self.LIMIT-len(self.data)))
                        self.data.extend(chunk[:keep])
                        self.discarded_frames += (len(chunk)-keep)//4
        except OSError as error:
            self.error = str(error)

    def arm(self):
        with self.lock:
            self.data.clear(); self.active = True
            self.discarded_frames = 0

    def ready(self):
        with self.lock:
            return len(self.data) >= 48000 * 4 * MIN_SECONDS

    def finish(self, *, continuous=False):
        with self.lock:
            self.active = False
            data = bytes(self.data); self.data.clear()
            error = self.error
            discarded = self.discarded_frames
            if len(self.header) != 44: error = 'missing WAV header'
        result = waveform(data,continuous=continuous)
        result['discarded_frames'] = discarded
        if error:
            result['failures'].append(error); result['status'] = 'fail'
        return result

    def close(self):
        self.stop.set(); self.thread.join(timeout=1)
        os.close(self.fd)
        self.path.unlink(missing_ok=True)
