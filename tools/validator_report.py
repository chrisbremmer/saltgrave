#!/usr/bin/env python3
"""Summarise the RDP validator's messages in a debug log from a VALIDATE build.

    python3 tools/validator_report.py emu/shots.log

The SDK's validator can read one stretch of RDP commands twice (the race is
described above validate_watch() in src/n64/gfx.c). The second reading judges
the stretch against the modes it ended with, so it can report faults in
commands the RDP ran once, correctly. The ROM marks every such stretch of the
2D overlay in the log; this script counts the messages inside those marks
apart from the rest. Only the rest describe what was drawn.

Exit status: 0 when no message describes what was drawn, 1 otherwise.
"""
import collections
import re
import sys

CMD = re.compile(r"^\[0x([0-9a-fA-F]+)\]")
MSG = re.compile(r"^\[RDPQ_VALIDATION\] (ERROR|WARN|CRASH): (.*)")
BEGIN = re.compile(r"^VALIDATE reread begin 0x([0-9a-fA-F]+) 0x([0-9a-fA-F]+)")
END = re.compile(r"^VALIDATE reread end")
OUTSIDE = re.compile(r"^VALIDATE repeat outside the overlay")

# The ROM's mark is printed after the validator has judged the first command
# of a stretch, so a message about that command comes a few lines before it.
LOOK_BACK = 12


def report(path):
    real = collections.Counter()
    reread = collections.Counter()
    stretches = outside = 0
    active = None          # (start, end) of the stretch being read again
    last_cmd = None        # address of the last command the validator echoed
    recent = []            # (line number, address, text) of messages not inside a mark

    with open(path, errors="replace") as log:
        for n, line in enumerate(log):
            m = CMD.match(line)
            if m:
                last_cmd = int(m.group(1), 16)
                continue
            m = BEGIN.match(line)
            if m:
                active = (int(m.group(1), 16), int(m.group(2), 16))
                stretches += 1
                for item in [r for r in recent if n - r[0] <= LOOK_BACK and active[0] <= r[1] < active[0] + 16]:
                    recent.remove(item)
                    real[item[2]] -= 1
                    reread[item[2]] += 1
                continue
            if END.match(line):
                active = None
                continue
            if OUTSIDE.match(line):
                outside += 1
                continue
            m = MSG.match(line)
            if not m:
                continue
            text = "%s: %s" % (m.group(1), m.group(2).strip())
            if active and last_cmd is not None and active[0] <= last_cmd < active[1]:
                reread[text] += 1
            else:
                real[text] += 1
                recent.append((n, last_cmd if last_cmd is not None else -1, text))

    real = +real
    print("RDP validator messages about what was drawn: %d" % sum(real.values()))
    for text, count in real.most_common():
        print("  %4d  %s" % (count, text))
    print("Stretches of the 2D overlay the validator read twice: %d, with %d messages from the second reading"
          % (stretches, sum(reread.values())))
    for text, count in reread.most_common():
        print("  %4d  %s" % (count, text))
    if outside:
        print("Buffers outside the overlay sent twice in a row: %d (not classified)" % outside)
    return 1 if real else 0


if __name__ == "__main__":
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    sys.exit(report(sys.argv[1]))
