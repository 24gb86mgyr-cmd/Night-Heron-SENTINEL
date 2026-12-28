#!/bin/sh
# Installs files only. Does not pair, flash, or start the radio.
set -eu
ROOT=$(CDPATH= cd -- "$(dirname "$0")/.." && pwd)
install -d /opt/nh-nexus /etc/nh-nexus
cp -a "$ROOT/nh_nexus" /opt/nh-nexus/
install -m 0644 "$ROOT/deploy/nh-nexus.service" /etc/systemd/system/nh-nexus.service
if [ ! -f /etc/nh-nexus/gateway.json ]; then
  install -m 0644 "$ROOT/deploy/gateway.json.example" /etc/nh-nexus/gateway.json
fi
echo "NH-NEXUS files installed. Not started."
echo "Set backend_deadline_s in /etc/nh-nexus/gateway.json first."
echo "The published contract omitted that number."
echo "Bond the adapter out of band, then: systemctl enable --now nh-nexus.service"
