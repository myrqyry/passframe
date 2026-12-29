# NVIDIA X11 system-display provisioning (offline preparation)

This is the next backend candidate for the real desktop, not a
replacement for the working nested and Mutter backends. NVIDIA
documents ConnectedMonitor (connection detection override) and
CustomEDID (per-display EDID override):
https://download.nvidia.com/XFree86/Linux-x86_64/620.70.06/README/xconfigoptions.html
The override affects detection, including existing physical outputs;
explicitly preserve all detected physical displays. Do not apply
a generic Device section that could override a different GPU.
Do not globally disable mode validation.

The offline provisioning helper accepts an existing Xorg config,
a uniquely named NVIDIA Screen, explicit physical DFP identifiers,
and a distinct candidate DFP. It refuses conflicting display
overrides, duplicate/ambiguous targets and non-NVIDIA device
sections. It creates a new directory containing the exact original,
two-option candidate, unified diff, 128-byte EDID and checksums.
No system write, driver load, live RandR change or privilege use.
Existing MetaModes are untouched; the initial intent is to keep
physical display placement and enable the reserved output only on
explicit request. The driver may still behave differently at login.

Example, only after verifying actual NV-CONTROL device identities:

    python3 adapters/nvidia-display/provision.py --config /etc/X11/xorg.conf --screen Screen0 --physical DFP-2 DFP-3 --target DFP-5 --out build/my-display-plan

Host evidence 2026-12-03: RTX 2070 SUPER, NVIDIA 620.73.04, Cinnamon
X11, one NVIDIA-0 RandR provider (3 CRTCs), two active outputs:
HDMI-0/DFP-2 at 3840x2160 +0+0 and DP-2/DFP-3 at 1920x1080
+905+2160. DP-4/DFP-5 (Connector-2) is disconnected and on a
different named connector from the active pair. Candidate only;
successful DisplayPort link/mode acceptance is not established.
The live Xorg file contains an unused Screen1 definition; the plan
leaves it and all original options exactly intact.

Staged build/nvidia-plan.bjPzw2/staged contains the machine-specific
candidate; the source Xorg config is byte-identical to the original.
NVIDIA's own nvidia-xconfig --tree parser accepts the candidate
without altering it. parse-edid reports correct checksum.
Independent distro edid-decode --check (extracted, not installed)
reports EDID conformity PASS: APB AppBridge, 8-bit RGB DisplayPort,
1280x720 at exactly 60 Hz, 74.25 MHz, 45 kHz horizontal, correct
range limits and checksum. Initial fixed mode intentionally modest.
This is EDID and configuration syntax qualification, NOT NVIDIA
driver acceptance, a new active monitor, or accelerated game capture.

## First live activation gate (requires local operator)

Only proceed with physical access and a known way to reach a text
console if graphical login fails. Review the diff and verify the
staged hashes and exact live config match. Make a root-owned backup
of the original config before installing the EDID and candidate.
Do not apply if the displays or config have changed. Restart the
graphical session once when no other work is active. If login or
physical displays fail, restore the original from the root-owned
backup at a text console and restart the graphical session.
No automatic reboot or forced remote restart.

After graphical login, first read NV-CONTROL/RandR and compare the
two real monitors' identities, modes, positions and primary output.
Require the candidate output to be connected with the exact staged
EDID and a valid 1280x720 mode before any activation. Then enable
only that output, using a tested non-overlapping placement and
checking the physical outputs remain unchanged. If it fails,
retire only that output or restore the backed-up config. Verify
Xinerama/RandR, Cinnamon settings, GL/Vulkan rendering and OBS
capture of the specific output; test repeat retirement, audio
routing and performance separately. Never use an arbitrary active
output or an xrandr --setmonitor logical rectangle as a substitute.

Privilege escalation is unavailable in the remote tool. No system
configuration changed, no new monitor exists on the live desktop,
and no dock backend is implemented for NVIDIA yet.

## Local activation handoff (2026-12-07)

User's actual priority is a system-wide, normally launched game's
selectable monitor, not a nested Gamescope display. Rechecked live
Xorg bytes, both physical outputs, primary and placement, NVIDIA
DFP identifiers, disconnected DP-4/DFP-5 and free third CRTC.
They match the staged plan exactly. NVIDIA 620.73.04 documents
ConnectedMonitor with CustomEDID as monitor simulation; DisplayPort
driver acceptance remains untested.

Machine-specific operator helpers in
build/nvidia-plan.bjPzw2/staged/activate-local.sh and
rollback-local.sh. Apply helper --check is read-only and passed;
both shell scripts parse, original/modified/EDID SHA-256 checks
pass, driver config parser and three provisioning tests pass.
Apply requires local administrator authorization and typing APPLY.
It refuses changed source files, existing EDID/backup and unexpected
live config, backs up the exact original at
/etc/X11/xorg.conf.appbridge-original, installs the EDID and replaces
Xorg config atomically. Rollback checks exact backup/current/EDID
hashes and refuses unrelated changes. No forced restart. Root paths
have not been modified or root execution exercised. Remote connector
explicitly blocks administrator commands; no bypass attempted.

After the local operator applies and restarts the graphical session,
read RandR and NV-CONTROL before enabling the third output; verify
physical monitor state and exact EDID. Enable DP-4 only if accepted,
verify real game-facing display enumeration, and then integrate the
native monitor capture path. Do not redirect to nested capture.
