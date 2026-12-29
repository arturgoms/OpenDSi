#!/bin/bash
# Build DSWiFi (BlocksDS tag v1.25.0-blocks, DSWiFi 0.4.2).
# - ipv4_only.patch, ARM9: lwIP IPv4 only (OpenDSi does not use IPv6: -14 KB code) and a larger TCP window (uploads).
# - lock_race.patch: a lock of the two processors could stay locked for ever.
# - wifi_scan_reentry.patch: clear stale scan completion state for the reference ARM7 driver.
# - wifi_start_recovery.patch: preserve firmware readiness events and allow retrying a failed startup.
# - wifi_start_poll.patch: poll the initial firmware handshake and retry failed AR6013 startup at a lower SDIO clock.
# The reference ARM7 driver works on the DSi XL AR6013. The hardened ARM7
# driver is retained as an opt-in build for investigating SDIO/SD concurrency.
# Set WIFI_HARDENED_ARM7=1 to apply the following additional patches:
# - arm7_safe.patch: SDIO wait limits, flow control and SD transfer coordination.
# - wifi_restart.patch: initialize the WMI state before starting the radio, and allow cancelled initialization to recover.
# - wifi_mailbox.patch: use the mailbox's valid-header flag, verify the RTC clock setup, and record radio startup stages.
# - wifi_bmi.patch: respect bootloader command credits and reset timing on AR6013 radios.
# Output: third_party/dswifi_ipv4/lib/libdswifi9.a and libdswifi7.a (used by src/Makefile.arm9 and src/Makefile.arm7).
set -e
HERE="$(cd "$(dirname "$0")" && pwd)"
source "$HERE/../../env.sh"
WORK="$(mktemp -d)"
git clone -q https://github.com/blocksds/dswifi.git "$WORK/dswifi"
cd "$WORK/dswifi"
git checkout -q v1.25.0-blocks
git apply "$HERE/ipv4_only.patch" "$HERE/lock_race.patch"
if [ "${WIFI_HARDENED_ARM7:-0}" = 1 ]; then
    git apply "$HERE/arm7_safe.patch"
    git apply "$HERE/wifi_restart.patch"
    git apply "$HERE/wifi_mailbox.patch"
    git apply "$HERE/wifi_bmi.patch"
else
    git apply "$HERE/wifi_scan_reentry.patch"
    git apply "$HERE/wifi_start_recovery.patch"
    git apply "$HERE/wifi_start_poll.patch"
fi
make -f Makefile.arm9 -j8 ENABLE_LWIP=1
make -f Makefile.arm7 -j8
mkdir -p "$HERE/lib"
cp lib/libdswifi9.a lib/libdswifi7.a "$HERE/lib/"
echo "built: $HERE/lib/libdswifi9.a libdswifi7.a"
