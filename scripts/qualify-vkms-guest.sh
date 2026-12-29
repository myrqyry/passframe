#!/usr/bin/env bash
# No host KMS access, root privileges, device passthrough, network or disks.
set -euo pipefail
cd "$(dirname "$0")/.."
if [[ $# != 2 ]]; then
    echo 'Usage: qualify-vkms-guest.sh KERNEL_IMAGE MATCHING_VKMS_KO_ZST' >&2
    exit 2
fi
kernel=$(realpath -e "$1")
module=$(realpath -e "$2")
[[ -f "$kernel" && -r "$kernel" && -f "$module" && -r "$module" ]]
[[ -r /dev/kvm && -w /dev/kvm ]]
mkdir -p build
d=$(mktemp -d "$PWD/build/vkms-qualification.XXXXXX")
echo "EVIDENCE=$d"
sha256sum "$kernel" "$module" >"$d/inputs.sha256"
mkdir -p "$d/root"/{dev,proc,sys,bin,tmp}
cp "$(command -v busybox)" "$d/root/bin/busybox"
gcc -static -O2 -Wall -Wextra -Werror $(pkg-config --cflags libdrm) \
    adapters/vkms/guest_probe.c $(pkg-config --static --libs libdrm) -o "$d/root/bin/guest-probe"
zstd -q -d "$module" -o "$d/root/vkms.ko"
cat >"$d/root/init" <<'GUEST'
#!/bin/busybox sh
export PATH=/bin
busybox mount -t devtmpfs devtmpfs /dev || exit 1
busybox mount -t proc proc /proc || exit 1
busybox mount -t sysfs sysfs /sys || exit 1
busybox mount -t debugfs debugfs /sys/kernel/debug || exit 1
echo GUEST_KERNEL=$(busybox uname -r)
if [ -e /dev/dri/card0 ]; then echo UNEXPECTED_CARD; busybox poweroff -f; fi
echo GUEST_NO_CARD_BEFORE_LOAD
busybox insmod /vkms.ko create_default_dev=1 || { echo GUEST_LOAD_FAILED; busybox poweroff -f; }
busybox sleep 1
busybox ls -l /sys/class/drm
crc=$(busybox find /sys/kernel/debug/dri -name control | busybox grep '/crtc-0/crc/control$')
if [ -z "$crc" ]; then echo GUEST_NO_CRC; busybox poweroff -f; fi
arg=
if busybox grep -q 'appbridge_same_pattern=1' /proc/cmdline; then arg=--same-pattern; fi
busybox timeout 15 /bin/guest-probe /dev/dri/card0 "${crc%/control}" $arg
rc=$?
if busybox rmmod vkms && [ ! -e /dev/dri/card0 ]; then
    echo GUEST_DEVICE_RETIRED
else
    echo GUEST_RETIRE_FAILED
    busybox poweroff -f
fi
case "$arg:$rc" in
    :0) echo GUEST_RESULT=PASS ;;
    --same-pattern:3) echo GUEST_RESULT=REJECTED_IDENTICAL ;;
    *) echo GUEST_RESULT=FAIL ;;
esac
busybox poweroff -f
GUEST
chmod +x "$d/root/init"
(cd "$d/root"; find . -print0 | cpio --null -o -H newc --quiet | gzip -1 >../initramfs.cpio.gz)
for trial in positive identical; do
    arg=
    [[ "$trial" != identical ]] || arg=appbridge_same_pattern=1
    timeout -k 3 45 qemu-system-x86_64 -enable-kvm -cpu host -smp 2 -m 512 \
        -nodefaults -display none -serial stdio -monitor none -net none -no-reboot \
        -kernel "$kernel" -initrd "$d/initramfs.cpio.gz" \
        -append "console=ttyS0 rdinit=/init loglevel=3 panic=-1 $arg" >"$d/$trial.log" 2>&1
    cat "$d/$trial.log"
    grep -q '^GUEST_NO_CARD_BEFORE_LOAD' "$d/$trial.log"
    grep -q '^GUEST_DEVICE_RETIRED' "$d/$trial.log"
    test "$(grep -c '^VKMS_WRITEBACK_PIXELS ' "$d/$trial.log")" = 3
    for seq in 0 1 2; do
        grep -q "^VKMS_WRITEBACK_PIXELS sequence=$seq pixels=921600 mismatches=0 wrong_pattern_mismatches=921600" "$d/$trial.log"
    done
done
grep -q '^GUEST_RESULT=PASS' "$d/positive.log"
grep -q '^VKMS_SCANOUT_PASS' "$d/positive.log"
grep -q '^VKMS_WRITEBACK_PASS' "$d/positive.log"
grep -q '^GUEST_RESULT=REJECTED_IDENTICAL' "$d/identical.log"
grep -q '^VKMS_SCANOUT_REJECT_IDENTICAL' "$d/identical.log"
! grep -Eq '^VKMS_(SCANOUT|WRITEBACK)_PASS' "$d/identical.log"
touch "$d/PASS"
echo VKMS_GUEST_QUALIFIED
