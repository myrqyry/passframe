# Native X11 compatibility for the independent nested display

> Historical X11 qualification. For later installed frontend status and limits, see [current status](current-status.md).

2026-12-03, Linux workstation. The existing independent Wayland controller
can optionally own a second, rootful host XWayland server. It
uses a server-assigned free display number, a random MIT cookie
in a private 0600 Xauthority file, no TCP listener, and the
private compositor socket. Startup requires actual authorized
1280x720 X11 geometry and rejection of an unauthenticated client.
No modifications to the desktop Xauthority, Xorg configuration
or RandR layout. No silent fallback to the host display.

    appbridge display --x11 --monitor default
    appbridge display-run --x11 -- glxgears

Run another native X11 application by supplying its executable
and arguments. Wayland clients can still use display-run without
--x11. X11 and Wayland are separate surfaces inside the nested
compositor, not an extended desktop monitor. Existing running
applications cannot automatically be moved into this server.
Save/close applications before stopping. The owner stops the
X11 server before its compositor and removes private credentials.
The OBS dock includes an opt-in X11 compatibility checkbox.

## Actual evidence

build/nested-x11-probe.mgvlv6wg: separate rootful server :1,
authorized xdpyinfo succeeds, unauthorized fails; GLX direct
rendering and accelerated radeonsi on AMD Raphael integrated GPU.
No software-rendering fallback requested.

build/nested-x11-qualification.03uiksqr: same through the installed
CLI, private 1280x720 mode and authentication checks. Native
vkcube reported selecting NVIDIA RTX 2070 SUPER; sustained OBS
capture qualification used glxgears (AMD GLX), not vkcube.
Actual installed video/audio modules, independently launched X11
glxgears and paplay: 702 raw callbacks, 690 visible, 646 changes;
562 audio blocks, 560 audible, zero invalid/reversed, 11480ms
overlap. GPU 688 received, 7 dropped, 681 submitted, 680
published, zero rejected. Receiver and audio exit zero, owner
EOF retires compositor with exit zero, private Xauthority and
manifest removed, stale X11 access fails, default sink unchanged.
No live OBS scenes or desktop monitor settings edited. No
physical latency or arbitrary game compatibility claim.

155 Python tests and native discovery CTest pass. Updated dock
build qualified for isolated GUI startup separately; live OBS
running, no replacement of loaded frontend. CLI is already
installed via symlink.

## True OS-visible monitor — capability correction and blocker

The earlier modinfo check omitted /usr/sbin from PATH. Actual
kernel 7.0.0-44-generic has signed in-tree vkms.ko.zst,
CONFIG_DRM_VKMS=m. /usr/sbin/modprobe -n -v vkms resolves it;
no module loaded or configfs VKMS directory. EVDI not present.
The kernel documentation describes VKMS as software-only KMS:
https://www.kernel.org/doc/html/latest/gpu/vkms.html
A VKMS connector alone does not prove NVIDIA Xorg will expose
it as a usable GPU-accelerated extended desktop.

Read-only NVIDIA query shows only HDMI-0 and DP-2 connected and
enabled, CurrentMetaMode unchanged, ConnectedDisplays read-only.
For installed driver 620.73.04, ConnectedMonitor/UseDisplayDevice
are X configuration options:
https://download.nvidia.com/XFree86/Linux-x86_64/620.73.04/README/xconfigoptions.html
No forcing disconnected connectors, kernel loads, driver
installation, or active Xorg restart attempted. Native Windows
Zako test remains unavailable: the secondary test host is currently Linux Mint
22.3, kernel 7.0.0-43, not Windows or WSL. A real monitor
backend needs a controlled driver/compositor qualification.
