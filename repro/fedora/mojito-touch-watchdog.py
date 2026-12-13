#!/usr/bin/python3
# Watch the NT36536 IRQ rate and reinitialize the TDDI when it storms.
# Bad state (observed 2026-12-13): ~700-800 interrupts/s with no touch data;
# a DSI mode cycle (panel unprepare/prepare) re-downloads firmware and clears
# it.  This is the userspace counterpart of the recorded TE workaround.
import subprocess
import time

IRQ_NAME = "nt36536"
THRESHOLD = 300      # interrupts/s
SAMPLE = 2           # seconds
MODE_120 = ["kscreen-doctor", "output.DSI-1.mode.3840x2560@120"]
MODE_144 = ["kscreen-doctor", "output.DSI-1.mode.3840x2560@144"]


def irq_count():
    try:
        with open("/proc/interrupts") as f:
            for line in f:
                if IRQ_NAME in line:
                    return int(line.split()[1])
    except OSError:
        pass
    return None


def run(cmd):
    subprocess.run(cmd, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)


def main():
    prev = irq_count()
    time.sleep(SAMPLE)
    while True:
        cur = irq_count()
        rate = 0 if prev is None or cur is None else (cur - prev) / SAMPLE
        prev = cur
        if rate > THRESHOLD:
            print(f"touch irq storm {rate:.0f}/s: cycling DSI", flush=True)
            run(MODE_120)
            time.sleep(2)
            run(MODE_144)
            time.sleep(5)
            prev = irq_count()
        time.sleep(SAMPLE)


if __name__ == "__main__":
    main()
