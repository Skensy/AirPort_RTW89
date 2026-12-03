#!/bin/sh
# SPDX-License-Identifier: GPL-2.0 OR BSD-3-Clause
set -eu
patch_dir=$(cd "$(dirname "$0")" && pwd)
dest=$1
if [ -e "$dest" ]; then
    echo "Source directory already exists. Save local edits and move it aside before preparing updated inputs: $dest" >&2
    exit 1
fi
mkdir -p "$(dirname "$dest")"
work=$(mktemp -d "${dest}.XXXXXX")
trap 'rm -rf "$work"' EXIT
trap 'exit 1' HUP INT TERM
cd "$work"
archive="$patch_dir/../../third_party/rtl8822ce/AirPort_RTW88-Source.zip"
echo "3d696ccc8066603044d280b01e1784bcc91fad1f1c8d2b2156f3df07308a47ba  $archive" | shasum -a 256 -c -
unzip -q "$archive"
cd AirPort_RTW88/Feixiao
patch -F 0 -p1 < "$patch_dir/tahoe-retries.patch"
patch -F 0 -p1 < "$patch_dir/tahoe-multicast.patch"
cd ..
patch -F 0 -p1 < "$patch_dir/tahoe-audit.patch"
patch -F 0 -p1 < "$patch_dir/tahoe-awdl-tx.patch"
patch -F 0 -p1 < "$patch_dir/tahoe-awdl-adaptive.patch"
patch -F 0 -p1 < "$patch_dir/tahoe-awdl-channel-rate.patch"
patch -F 0 -p1 < "$patch_dir/tahoe-awdl-feedback.patch"
patch -F 0 -p1 < "$patch_dir/tahoe-hotspot-scan.patch"
patch -F 0 -p1 < "$patch_dir/tahoe-hotspot-wire.patch"
patch -F 0 -p1 < "$patch_dir/tahoe-hotspot-5ghz.patch"
patch -F 0 -p1 < "$patch_dir/tahoe-station-rx.patch"
patch -F 0 -p1 < "$patch_dir/tahoe-wifi-airdrop.patch"
patch -F 0 -p1 < "$patch_dir/tahoe-awdl-queue.patch"
patch -F 0 -p1 < "$patch_dir/tahoe-awdl-flow.patch"
patch -F 0 -p1 < "$patch_dir/tahoe-rtlairlink.patch"
patch -F 0 -p1 < "$patch_dir/tahoe-awdl-ht.patch"
patch -F 0 -p1 < "$patch_dir/tahoe-awdl-ampdu.patch"
patch -F 0 -p1 < "$patch_dir/tahoe-awdl-traffic.patch"
patch -F 0 -p1 < "$patch_dir/tahoe-llw0.patch"
patch -F 0 -p1 < "$patch_dir/tahoe-llw0-reuseport.patch"
patch -F 0 -p1 < "$patch_dir/tahoe-llw0-sftrace.patch"
patch -F 0 -p1 < "$patch_dir/tahoe-wifi-speed.patch"
patch -F 0 -p1 < "$patch_dir/tahoe-d27-version.patch"
patch -F 0 -p1 < "$patch_dir/tahoe-d27-pci.patch"
patch -F 0 -p1 < "$patch_dir/tahoe-d27-rx.patch"
patch -F 0 -p1 < "$patch_dir/tahoe-d27-scan.patch"
patch -F 0 -p1 < "$patch_dir/tahoe-d27-awdl-ba.patch"
patch -F 0 -p1 < "$patch_dir/tahoe-d27-llw-routing.patch"
patch -F 0 -p1 < "$patch_dir/tahoe-d27-continuity.patch"
patch -F 0 -p1 < "$patch_dir/tahoe-d27-routing-tests.patch"
patch -F 0 -p1 < "$patch_dir/tahoe-d28-version.patch"
patch -F 0 -p1 < "$patch_dir/tahoe-d28-llw-worker.patch"
patch -F 0 -p1 < "$patch_dir/tahoe-d29-version.patch"
patch -F 0 -p1 < "$patch_dir/tahoe-d29-llw-identity.patch"
patch -F 0 -p1 < "$patch_dir/tahoe-d29-station-power.patch"
patch -F 0 -p1 < "$patch_dir/tahoe-d29-power-tests.patch"
cp "$patch_dir/../kext/rtw89_scan_ioctl.hpp" Feixiao/src/kext/
cd "$work"
touch .prepared
mv "$work" "$dest"
