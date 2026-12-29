"""Fail closed before the NVIDIA-dependent hybrid diagnostic launches."""
import argparse
import json
import re
import subprocess
from pathlib import Path

VERSION = re.compile(r"\d+\.\d+(?:\.\d+)?")

def assess_driver(loaded, status, stdout, stderr):
    loaded = loaded.strip()
    versions = sorted(set(line.strip() for line in stdout.splitlines() if line.strip()))
    result = dict(loaded_version=loaded or None, userspace_versions=versions,
                  query_exit=status, **{"pass": False})
    if status != 0:
        result["userspace_versions"] = []
        result["error"] = "\n".join(x.strip() for x in (stderr,stdout) if x.strip())[:1024] or "NVIDIA driver query failed"
    elif not VERSION.fullmatch(loaded):
        result["error"] = "Loaded NVIDIA kernel module version unavailable"
    elif not versions or any(not VERSION.fullmatch(v) for v in versions):
        result["error"] = "NVIDIA driver query did not return valid versions"
    elif versions != [loaded]:
        result["error"] = "Loaded NVIDIA module and userspace versions differ"
    else:
        result["pass"] = True
    return result

def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("report", type=Path)
    args = p.parse_args()
    try:
        loaded = Path("/sys/module/nvidia/version").read_text().strip()
    except OSError:
        loaded = ""
    try:
        q = subprocess.run(["nvidia-smi", "--query-gpu=driver_version", "--format=csv,noheader"],
                           capture_output=True, text=True, timeout=5, check=False)
        result = assess_driver(loaded, q.returncode, q.stdout, q.stderr)
    except (OSError, subprocess.TimeoutExpired) as exc:
        result = assess_driver(loaded, None, "", str(exc))
    args.report.write_text(json.dumps(result, indent=2)+"\n")
    print(json.dumps(result, indent=2))
    return 0 if result["pass"] else 1

if __name__ == "__main__":
    raise SystemExit(main())
