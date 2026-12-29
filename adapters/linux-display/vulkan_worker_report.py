"""Qualify the asynchronous worker using a real receiver's retirement log."""
import re
import sys
from pathlib import Path


def qualify(log):
    workers = re.findall(r"Vulkan worker begun=(\d+) polls=(\d+) collected=(\d+) drained=(\d+)", log)
    stats = re.findall(r"stats received=(\d+) dropped=(\d+) rejected=(\d+) submitted=(\d+) published=(\d+) removed=(\d+) early_returned=(\d+)", log)
    if len(workers) != 1 or len(stats) != 1:
        raise ValueError("Missing or ambiguous asynchronous worker evidence")
    begun, polls, collected, drained = map(int, workers[0])
    received, dropped, rejected, submitted, published, removed, returned = map(int, stats[0])
    # A producer-stage removal cancels an unread input, rather than a submitted GPU lease.
    producer = re.findall(r"Producer fences accepted=\d+ ready=\d+ deferred=\d+ cancelled=\d+ removed=(\d+)", log)
    producer_removed = int(producer[0]) if len(producer)==1 else 0
    if producer_removed > removed:
        raise ValueError("Invalid producer removal count")
    if not (begun > 0 and polls >= collected > 0 and begun == collected + drained
            and collected == submitted and returned == begun - (removed - producer_removed)
            and received == begun + dropped
            and 0 < published <= submitted and rejected == 0):
        raise ValueError("Asynchronous worker ownership/publication gate failed")
    return f"VULKAN_WORKER PASS begun={begun} polls={polls} collected={collected} drained={drained} published={published}"


if __name__ == "__main__":
    print(qualify(Path(sys.argv[1]).read_text()))
