"""Check notification ownership and fallback using private receiver evidence."""
import re
import sys
from pathlib import Path
from vulkan_worker_report import qualify


def verify(log, mode="native"):
    qualify(log)
    matches = re.findall(r"Vulkan hints armed=(\d+) events=(\d+) immediate=(\d+) early=(\d+) fallback=(\d+) retired=(\d+)", log)
    if len(matches) != 1:
        raise ValueError("Missing Vulkan notification evidence")
    armed, events, immediate, early, fallback, retired = map(int, matches[0])
    if armed < events or armed < retired or events + retired > armed:
        raise ValueError("Invalid Vulkan notification ownership")
    if mode == "native" and not (events + immediate > 0 and fallback == 0):
        raise ValueError("Native notification not qualified")
    if mode == "fallback" and fallback != 1:
        raise ValueError("Expected a single persistent fallback")
    if mode == "polling" and any((armed, events, immediate, early, fallback, retired)):
        raise ValueError("Polling baseline used notifications")
    return dict(armed=armed, events=events, immediate=immediate, early=early, fallback=fallback, retired=retired)


if __name__ == "__main__":
    print(verify(Path(sys.argv[1]).read_text(), sys.argv[2] if len(sys.argv)>2 else "native"))
