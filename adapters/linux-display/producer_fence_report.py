"""Validate producer-fence admission, submission and cancellation accounting."""
import re
import sys
from pathlib import Path


def verify(log, *, cancelled=None, deferred=False):
    records = re.findall(r"Producer fences accepted=(\d+) ready=(\d+) deferred=(\d+) cancelled=(\d+) removed=(\d+) errors=(\d+) watches=(\d+) fallback=(\d+)", log)
    workers = re.findall(r"Vulkan worker begun=(\d+) polls=(\d+) collected=(\d+) drained=(\d+)", log)
    stats = re.findall(r"stats received=(\d+) dropped=(\d+) rejected=(\d+) submitted=(\d+) published=(\d+) removed=(\d+) early_returned=(\d+)", log)
    if any(len(x)!=1 for x in (records, workers, stats)):
        raise ValueError("Missing producer-fence accounting")
    accepted, ready, waited, retired, removed, errors, watches, fallback = map(int, records[0])
    begun, polls, collected, drained = map(int, workers[0])
    received, dropped, rejected, submitted, published, total_removed, returned = map(int, stats[0])
    if not (accepted == ready + retired + errors and ready == begun > 0
            and removed <= retired and waited <= accepted and watches <= waited
            and fallback <= waited and errors == rejected == 0
            and begun == collected + drained and collected == submitted
            and total_removed >= removed and returned == begun - (total_removed - removed)
            and received == begun + dropped and 0 < published <= submitted):
        raise ValueError("Producer fence ownership gate failed")
    if cancelled is not None and retired != cancelled:
        raise ValueError("Unexpected pending producer retirement")
    if deferred and not waited:
        raise ValueError("No deferred producer lease")
    return dict(accepted=accepted, ready=ready, deferred=waited, cancelled=retired,
                removed=removed, watches=watches, fallback=fallback, published=published)


def verify_failure(log, mode):
    messages = {"timeout": "DMA-BUF producer fence not ready",
                "error": "DMA-BUF producer fence failed"}
    if mode not in messages or log.count("PRODUCER_FAULT "+mode+"\n")!=1:
        raise ValueError("Missing fault injection evidence")
    if log.count(messages[mode]+" (serial ")!=1:
        raise ValueError("Missing expected producer failure")
    records = re.findall(r"Producer fences accepted=(\d+) ready=(\d+) deferred=(\d+) cancelled=(\d+) removed=(\d+) errors=(\d+) watches=(\d+) fallback=(\d+)", log)
    workers = re.findall(r"Vulkan worker begun=(\d+) polls=(\d+) collected=(\d+) drained=(\d+)", log)
    stats = re.findall(r"stats received=(\d+) dropped=(\d+) rejected=(\d+) submitted=(\d+) published=(\d+) removed=(\d+) early_returned=(\d+)", log)
    completed = re.findall(r"Vulkan command allocations=\d+ fences=\d+ completed=(\d+)", log)
    visible = re.findall(r"DISPLAY_OBS frames=(\d+) nonblack=(\d+) changes=\d+ source=(\d+)x(\d+)", log)
    returned = re.findall(r"Producer fence failed lease returned=([01])", log)
    if any(len(x)!=1 for x in (records,workers,stats,completed,visible,returned)):
        raise ValueError("Missing failure ownership evidence")
    accepted, ready, deferred, cancelled, removed, errors, watches, fallback = map(int,records[0])
    begun, polls, collected, drained = map(int,workers[0])
    received, dropped, rejected, submitted, published, total_removed, early = map(int,stats[0])
    frames, nonblack, width, height = map(int,visible[0])
    if not (accepted==31 and ready==begun==collected==submitted==published==early==int(completed[0])==30
            and errors==rejected==1 and cancelled==removed==total_removed==drained==0
            and received==begun+dropped+rejected and polls>=collected
            and returned==["1"] and frames>30 and nonblack>0 and width==height==0
            and watches<=deferred and fallback<=deferred
            and (mode!="timeout" or deferred>0)):
        raise ValueError("Failed producer input was not safely retired")
    return dict(mode=mode,published=published,failed_inputs=errors,source_cleared=True)


if __name__ == "__main__":
    log=Path(sys.argv[1]).read_text()
    print(verify_failure(log,sys.argv[2]) if len(sys.argv)>2 else verify(log))
