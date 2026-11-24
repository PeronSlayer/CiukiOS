"""Shared bounded serial guest clock for acceptance and sustained play."""
import bisect
import re

GUEST_RATE_MIN = 0.1
GUEST_RATE_MAX = 4.0
GUEST_MS = re.compile(r'(?:^| )(?:window_tick_ms|tick_ms|start_ms|end_ms)=(\d{1,20})(?= |$)')


class GuestTime:
    """Bounded guest/host conversion from absolute kernel serial timestamps.

    See docs/validation/fx-cxaccrun.md. A budget's start never moves when
    samples stop, so even a stalled guest has a finite host deadline.
    """
    def __init__(self):
        self.boot = None; self.anchor = None; self.high_ms = None
        self.last_serial_guest_ms = None; self.last_serial_host_seconds = None
        self.measured_rate = None; self.samples = 0
        self.host_origin = 0; self.epoch_base = 0; self.history = []

    @property
    def rate(self):
        return min(GUEST_RATE_MAX, max(GUEST_RATE_MIN, self.measured_rate or 1.0))

    def observe(self, row):
        host = None if row['t'] is None else self.host_origin + row['t']
        if row['boot'] != self.boot:
            if self.boot is not None and host is not None:
                # Preserve elapsed case time and the last measured rate over
                # a reboot, but never subtract stamps from different boots.
                self.epoch_base = self.estimate(host)
                self._point(host, self.epoch_base)
            self.boot = row['boot']; self.anchor = None; self.high_ms = None
            self.last_serial_guest_ms = None; self.last_serial_host_seconds = None
            self.samples = 0
        values = [int(m[1]) for m in GUEST_MS.finditer(row['text'])]
        if not values:
            return
        guest = max(values)
        self.last_serial_guest_ms = guest; self.last_serial_host_seconds = row['t']
        if host is None or (self.high_ms is not None and guest <= self.high_ms):
            return
        self.high_ms = guest; self.samples += 1
        if self.anchor is None:
            self.anchor = (host, guest)
            self._point(host, self.epoch_base + guest / 1000)
        elif host - self.anchor[0] >= 1.0:
            self.measured_rate = (guest - self.anchor[1]) / (1000 * (host - self.anchor[0]))
            self.anchor = (host, guest)
            self._point(host, self.epoch_base + guest / 1000)

    def _point(self, host, guest):
        if self.history and host == self.history[-1][0]:
            self.history[-1] = (host, guest)
        else:
            self.history.append((host, guest))

    def estimate(self, host):
        if not self.history:
            return (host - self.host_origin) * self.rate
        index = bisect.bisect_right(self.history, (host, float('inf')))
        if index == len(self.history):
            stamp, guest = self.history[-1]
            return guest + (host - stamp) * self.rate
        if index == 0:
            stamp, guest = self.history[0]
            rate = ((self.history[1][1] - guest) / (self.history[1][0] - stamp)
                    if len(self.history) > 1 else self.rate)
            return guest + (host - stamp) * rate
        a, b = self.history[index - 1], self.history[index]
        return a[1] + (host - a[0]) * (b[1] - a[1]) / (b[0] - a[0])

    def deadline(self, start, seconds):
        target = self.estimate(start) + seconds
        # Interpolate observed intervals, extrapolate only the unobserved
        # tail. A faster new rate must not reprice an entire slow step.
        low, high = 0, len(self.history)
        while low < high:
            middle = (low + high) // 2
            if self.history[middle][1] < target:
                low = middle + 1
            else:
                high = middle
        if low and low < len(self.history):
            a, b = self.history[low - 1], self.history[low]
            deadline = a[0] + (target - a[1]) * (b[0] - a[0]) / (b[1] - a[1])
        else:
            stamp, guest = self.history[-1] if low else self.history[0] if self.history else (start, self.estimate(start))
            deadline = stamp + (target - guest) / self.rate
        return max(start + seconds / GUEST_RATE_MAX, min(start + seconds / GUEST_RATE_MIN, deadline))

    def expired(self, deadline, seconds, now):
        # Callers keep nominal host deadlines for payload-renewal accounting.
        return now >= self.deadline(deadline - seconds, seconds)

    def summary(self):
        return {'boot': self.boot, 'last_serial_guest_ms': self.last_serial_guest_ms,
                'last_serial_host_seconds': self.last_serial_host_seconds,
                'guest_host_rate': self.measured_rate, 'timeout_rate': self.rate,
                'rate_floor': GUEST_RATE_MIN, 'rate_ceiling': GUEST_RATE_MAX, 'samples': self.samples}

