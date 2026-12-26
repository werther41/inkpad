#!/usr/bin/env python3
"""Record the device's serial output, reconnecting while it sleeps: serial_log.py PORT FILE [HOURS]"""
import sys, time
import serial
port, path, hours = sys.argv[1], sys.argv[2], float(sys.argv[3]) if len(sys.argv) > 3 else 25
end, s, lost = time.time() + hours * 3600, None, False
with open(path, "a", encoding="utf8") as out:
    def say(t):
        out.write(time.strftime("%m-%d %H:%M:%S ") + t.rstrip() + "\n"); out.flush()
    while time.time() < end:
        try:
            if s is None:
                s = serial.Serial(); s.port, s.baudrate, s.timeout = port, 115200, 1
                s.dtr = s.rts = True  # both on: RTS alone, even for a moment, resets the board
                s.open()
                if lost: say("--- connected")
                lost = False
            line = s.readline()
            if line: say(line.decode("utf8", "replace"))
        except (OSError, serial.SerialException):
            if not lost: say("--- disconnected")
            lost, s = True, None
            time.sleep(0.2)
