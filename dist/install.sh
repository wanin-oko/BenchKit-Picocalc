#!/bin/sh
# Install BenchKit on the Luckfox Lyra (run as root).
#   sh install.sh              install /usr/bin/benchkit + the service (not enabled)
#   sh install.sh --autostart  also start BenchKit on tty1 at boot instead of the
#                              Calculinux console (cruft); quitting hands tty1 back.
set -e
HERE=$(cd "$(dirname "$0")" && pwd)

# Calculinux mounts the root filesystem read-only
RO=0
if grep -qE '^[^ ]+ / [^ ]+ ro[, ]' /proc/mounts; then RO=1; mount -o remount,rw /; fi

install -m 755 "$HERE/benchkit" /usr/bin/benchkit
[ -f "$HERE/benchkit-start" ] && install -m 755 "$HERE/benchkit-start" /usr/bin/benchkit-start
install -m 644 "$HERE/benchkit.service" /usr/lib/systemd/system/benchkit.service
systemctl daemon-reload 2>/dev/null || true

if [ "$1" = "--autostart" ]; then
    systemctl enable benchkit.service
    systemctl disable cruft@tty1.service 2>/dev/null || true
    echo "BenchKit will start on tty1 at boot"
fi

sync
[ "$RO" = 1 ] && mount -o remount,ro /
echo "installed /usr/bin/benchkit ($(/usr/bin/benchkit --version))"
echo "start it now with: benchkit-start   (or: systemctl start benchkit)"
