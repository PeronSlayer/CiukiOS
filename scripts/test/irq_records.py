#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Reader of the shared-IRQ-chain records of a CiukiOS log (fx-irqchain round 3).

`[irq] quarantined irq=<n> owner=<name> unclaimed=<u> window=<w> mode=<m>` is
written by src/kernel/core/registry.c, one record per member of the line:

  mode=poll    the line was disabled by the stuck-line detector, as Linux
               kernel/irq/spurious.c `note_interrupt` ("Disabling IRQ #%d",
               v6.12): more than 99,900 of 100,000 interrupts unhandled. The
               members stay attached with valid leases and are polled every
               100 ms (`poll_spurious_irqs`, POLL_SPURIOUS_IRQ_INTERVAL): the
               devices on it WORK, more slowly. `unclaimed` is the trip's
               unhandled count (99,901 to 100,000), `window` is 100000.
  mode=masked  the line was quarantined for a corrupt member record (the
               chain's own integrity check, never a full work ring): its
               members are detached (`[irq] member_detached`) and the devices
               on it are lost until the next boot. `unclaimed` and `window`
               are the counts at that moment.
  no mode=     an image before fx-irqchain round 2: the line was masked after
               1000 consecutive unclaimed passes, its leases quarantined; the
               devices on it are lost.

A reader that treated every `[irq] quarantined` as "devices lost" would call a
working, polled USB keyboard, NIC or sound card dead. Use `lost_devices()`.
"""
import re
import sys

QUARANTINED = re.compile(
    r"\[irq\] quarantined irq=(?P<irq>\d+) owner=(?P<owner>\S+) unclaimed=(?P<unclaimed>\d+)"
    r"(?: window=(?P<window>\d+) mode=(?P<mode>poll|masked))?\s*$")
DETACHED = re.compile(r"\[irq\] member_detached irq=(?P<irq>\d+) owner=(?P<owner>\S+)\s*$")

# Linux v6.12 kernel/irq/spurious.c note_interrupt, and IRQ_CHAIN_* in
# src/kernel/include/ciuki/registry.h.
LINUX_WINDOW = 100000
LINUX_DISABLE_ABOVE = 99900


def classify(line):
    """One log line -> None, or a dict: kind, irq, owner and, for a
    quarantined record, state ("polled", "masked" or "legacy_masked"),
    devices_lost and the record's counts."""
    m = QUARANTINED.search(line)
    if m:
        mode = m.group("mode")
        state = {"poll": "polled", "masked": "masked", None: "legacy_masked"}[mode]
        return {"kind": "quarantined", "irq": int(m.group("irq")), "owner": m.group("owner"), "state": state,
                "devices_lost": state != "polled", "unclaimed": int(m.group("unclaimed")),
                "window": int(m.group("window")) if m.group("window") else None}
    m = DETACHED.search(line)
    if m:
        return {"kind": "member_detached", "irq": int(m.group("irq")), "owner": m.group("owner"),
                "state": "detached", "devices_lost": True}
    return None


def records(text):
    return [r for r in map(classify, text.splitlines()) if r]


def lost_devices(text):
    """(irq, owner) pairs whose device the log says is lost: members the chain
    detached, and members of a line masked by the integrity check or by an
    image before the detector followed Linux. A polled line loses none."""
    return sorted({(r["irq"], r["owner"]) for r in records(text) if r["devices_lost"]})


def polled_devices(text):
    """(irq, owner) pairs on a line the detector disabled and that no record
    reports lost: working, polled."""
    lost = set(lost_devices(text))
    return sorted({(r["irq"], r["owner"]) for r in records(text) if r["state"] == "polled"} - lost)


def main(argv):
    text = open(argv[1]).read() if len(argv) > 1 else sys.stdin.read()
    for irq, owner in lost_devices(text):
        print(f"lost    irq={irq} owner={owner}")
    for irq, owner in polled_devices(text):
        print(f"polled  irq={irq} owner={owner}")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
