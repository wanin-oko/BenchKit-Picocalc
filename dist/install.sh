#!/bin/sh
# Install BenchKit on the PicoCalc (run on the Lyra as root):
#   scp dist/* root@picocalc:/tmp/bk/ && ssh root@picocalc sh /tmp/bk/install.sh
#   add --autostart to launch it on tty1 at boot instead of the console login
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
install -m 755 "$HERE/benchkit" /usr/local/bin/benchkit
install -m 644 "$HERE/benchkit.service" /etc/systemd/system/benchkit.service 2>/dev/null || true
mkdir -p /root/benchkit/scripts /root/benchkit/logs
echo "installed /usr/local/bin/benchkit"
if [ "$1" = "--autostart" ] && command -v systemctl >/dev/null; then
  systemctl daemon-reload
  systemctl disable getty@tty1.service 2>/dev/null || true
  systemctl enable --now benchkit.service
  echo "BenchKit now starts at boot on tty1 (systemctl disable benchkit to undo)"
else
  echo "run it with: benchkit     (from the PicoCalc console, or 'benchkit --tty' over SSH)"
fi
