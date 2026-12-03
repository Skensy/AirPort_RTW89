# AirPort_RTW89

Native Wi-Fi on macOS for **Realtek rtw89 PCIe cards**, ported from the Linux
rtw89 driver. The card works from the Wi-Fi menu and System Settings like a
Mac's own.

> **Preview.** Works every day on the RTL8852BE it is developed on, and
> testers have it running on an RTL8852AE and an RTL8922DE. Other cards have
> not run it yet. Keep a USB stick that boots your current OpenCore EFI, in
> case macOS does not start.

## Supported cards

| Card | PCI ID (`10EC:`) | Wi-Fi | Status |
|---|---|---|---|
| RTL8852BE | `B852`, `B85B` | 6 | works |
| RTL8852AE | `8852`, `A85A` | 6 | works (testers) |
| RTL8922DE | `892D`, `882D`, `895D` | 7 | works (tester); 6 GHz and Wi-Fi 7 untested |
| RTL8852BTE | `B520` | 6 | untested |
| RTL8851BE | `B851` | 6 | untested |
| RTL8852CE | `C852` | 6E | works (tester) |
| RTL8922AE | `8922`, `892B` | 7 | untested |

USB versions of these cards are not supported.

### RTL8822CE on macOS Tahoe

Build **2.0.2d27 panicked at startup** on the RTL8822CE test machine. The AWDL timer scheduled the low-latency interface worker using a compatibility wrapper on a native kernel thread-call handle. Two boots reached the same call site at 9.60 and 9.65 seconds of uptime. Build **2.0.2d28** booted with the corrected worker on the same machine. Its station Wi-Fi stayed off even after an explicit power-on request. The radio and its PCI provider were in power state zero. The kernel also rejected the low-latency interface with `EBUSY` because both peer interfaces used the same Ethernet allocation ID.

Build **2.0.2d29** requests power for the station controller when it registers with IOKit. During a PCI power transition the driver records the requested radio state. It applies that state once the PCI function is accessible again. The low-latency interface now uses its BSD name as its allocation ID and keeps the AWDL MAC for packets.

The low-latency companion uses an IONetworkingFamily Ethernet controller with the `llw` name prefix and the AWDL MAC. The companion requests the transmit pull model required for Tahoe to attach a Skywalk flowswitch. The d26 companion used a standalone BSD ifnet. On the test machine that interface had `NOAUTONX`, and the Continuity Camera RTP connection failed twice when BSD requested a port reserved by Skywalk.

The station receive path keeps group and No-Ack frames outside unicast Block Ack reorder windows and tracks expiration per buffered frame. Directed off-channel scans stall and resume station output, preserve access points with the same SSID, and limit the narrow-channel retry to the affected BSSID/channel. PCI command buffers are released on submission failure and station output reports rejected writes. IPv6 ULA routing is scoped to the companion. UDP delivery and neighbor resolution use observed flows and address ownership. Inbound AWDL ADDBA/DELBA counters distinguish peer requests from the existing transmit agreement. AWDL receive aggregation is still pending. If both interfaces share an IPv6 address, the first UDP datagram stays on `awdl0` until an outgoing flow identifies its owner.

**Post-boot checks.** Confirm the driver and bridge UUIDs from the release below with `kmutil showloaded --list-only`. Check that station Wi-Fi powers on, associates and obtains an address on `en0`. Verify connectivity over that interface. With AWDL active, inspect `ifconfig -v llw0` for a link-local address, the `TXSTART` flag, and both `netif` and `flowswitch` UUIDs. With the iPhone disconnected from USB, open the Continuity Camera source twice, moving an object in view. Check the Apple service's per-session `#ofFramesDispatched` and the absence of an RTP bind error in each session. Measure station throughput and AirDrop separately in each direction. Hardware verification of the d29 station, sleep/wake and wireless camera paths is pending.

Build 2.0.2d21 adds A-MPDU aggregation to fast AWDL unicast. Once the rate
learner confirms an HT tier, the driver sends an ADDBA request (TID 0, 32-frame
window) to that peer inside its availability window. After an accepted
response, data to the peer uses QoS TID 0 in the agreement's sequence space,
HT frames carry the hardware AGG_EN bit, and the scheduler submits up to 32
frames per PCI notification, counting 8 us per extra subframe instead of a
separate channel access. Refusal, three unanswered requests, DELBA, or four
consecutive failed reports for aggregated frames fall back to single frames
for 30 s; a second teardown disables aggregation for that peer. The boot
argument `rtw88awdlampdu=0` keeps AWDL unaggregated. Telemetry:
`AWDL_AMPDU_STATE`, `_REQUESTS`, `_ACCEPTED`, `_REFUSED`, `_TEARDOWNS`,
`AWDL_AMPDU_TX`, `AWDL_QOS_TX`, `AWDL_AMPDU_REPORT_OK/FAIL`, `AWDL_BACK_RX`
and `AWDL_DATA_TX_AGGREGATED`. In the host queue simulation an 8,192-frame
backlog drains in 3,067 simulated ms instead of 5,017 ms, with 1,156 instead
of 2,806 PCI notifications.

On the same RTL8822CE and iPhone, an 817.5 MB AirDrop upload with d21 took
about 164 s (driver counters sampled every 2 s, so +/-2 s), about 5.0 MB/s
(d20: about 3.9 MB/s; d19: 2.17 MB/s). The iPhone accepted the first ADDBA
request with a 32-frame window and the agreement stayed active for the whole
transfer. Of 615,379 data frames, 589,937 left in A-MPDUs, with one PCI
notification per 12.8 frames. The driver recorded 5,240 successful and zero
failed reports for aggregated frames, no refusal or teardown, and zero HT or
legacy no-ACK reports. The median rate was about 3,820 frames per second and
the best 2 s sample reached about 6,140.

Build 2.0.2d20 extends the AWDL unicast rate ladder above 54 Mbps OFDM with
20 MHz short-GI HT MCS7 (72), MCS13 (115) and MCS15 (144 Mbps). Each tier
still needs 16 fresh firmware ACKs and a stronger peer RSSI (-50, -47 and
-44 dBm). A missed ACK at an HT tier steps the flow back to 54 Mbps without
the one-second 6 Mbps cooldown, and is counted in `AWDL_TX_STATUS_HT_NOACK`.
Legacy no-ACK handling is unchanged. Host tests cover the descriptors, the
promotion, the RSSI caps and the step-down.

On the same RTL8822CE and iPhone, an 817 MB AirDrop upload with d20 sent
about 584,000 AWDL data frames. Over the last 159.7 s of the transfer the
driver submitted 413,524 frames, 2,589 per second, about 3.9 MB/s at the
observed ~1,400 bytes per frame (d19: about 1,560 frames per second,
2.17 MB/s median). MCS15 carried 87% of all frames. The driver recorded
zero HT and zero legacy no-ACK reports, so the flow never stepped down from
an HT tier. These rates come from driver counters sampled every 2 s, not from
the sharing UI, and the transfer start was not captured.

Build 2.0.2d19 batches up to four PCI transmit descriptors per notification
during fast AWDL unicast. Discovery and low-rate frames trigger an immediate
notification. The scheduler flushes each partial batch before returning and
counts a failed PCI submission as a transmit error. `AWDL_DATA_TX_KICKS`
counts scheduler notifications to the radio.

In the same saturated host workload, 8,192 frames required 2,839 notifications
with d19, down from one per frame with d18. Both builds submitted all frames
in order in 6.133 simulated seconds with zero queue-full refusals. The d19
host tests also cover iPhone QoS data with an optional LLC length header and
the alternate AWDL data header, including mixed receive aggregates. Station
Wi-Fi reads the QoS TID and aggregation flag before optional HT Control.

On the RTL8822CE, three 32 MiB AirDrop uploads to an iPhone reached 2.15,
2.17 and 2.19 MB/s. The d18 median was 2.12 MB/s on the same devices.
Across the three d19 sends, the driver issued 28,197 PCI notifications for
72,483 data frames and recorded zero queue-full rejections, expirations or
hardware TX errors during the transfers. One producer wait timed out.
A 32 MiB return transfer reached 3.00 MB/s and matched the original file
byte for byte. Six 64 MiB Wi-Fi downloads from the local router reached
a median of 247.37 Mbit/s with d19 (247.51 Mbit/s over three runs with d18).

The PCI batching and receive-format changes adapt behavior from Anh Tài's
RTL8852BE implementation to the RTW88 backend. The 59.2 MB/s wire measurement
in that project was made on different hardware.
[RTLAirLink source revision](https://github.com/xnpty/RTLAirLink/tree/1268daa37e79c86ff4096fec1380c15b982ac92f)

Build 2.0.2d18 wakes blocked BSD output producers when eight AWDL queue slots
become available. It also signals the active IO80211 virtual output thread.
The interface filter and radio scheduler share a 512-packet limit. A producer
outside the radio work loop can wait up to 250 ms with the input lock released.
The radio work loop always uses nonblocking admission. Detaching the filter or
suspending the radio cancels outstanding waits.

On a physical d17 transfer, a 32 MiB file reached an iPhone over AWDL at
1.98 MB/s and the filter recorded 122,171 queue-full rejections. In a host test
with an eager sender and the production scheduler, d17 rejected 185,824 attempts
and d18 rejected zero. Both submitted 8,192 frames in 6.133 simulated seconds.
The d18 host run recorded 841 wake batches.

On the same Mac and iPhone, three subsequent 32 MiB AirDrop transfers with d18
completed at 1.43, 2.12 and 2.35 MB/s (median 2.12 MB/s), measured from the
first HTTP/3 upload write to the first response. The 512-slot queue reached
capacity and recorded zero queue-full rejections across all three transfers.
IO80211 received 3,306 space notifications. One wait timed out during the
second transfer, and the filter accepted every packet it saw.

For a physical comparison, measure
the increment of `AWDL_DATA_DROP_QUEUE_FULL`, `AWDL_DATA_SPACE_WAITS`,
`AWDL_DATA_SPACE_WAKES`, `AWDL_DATA_SPACE_NATIVE_WAKES` and
`AWDL_DATA_SPACE_TIMEOUTS` over a completed transfer.

Build 2.0.2d17 increases the AWDL transmit queue from 128 to 512 packets.
The output filter transfers the original packet to the queue and returns
`ENOBUFS` on saturation. The scheduler can refill the radio after 2 ms
during fast unicast transfers with firmware feedback. It rechecks both peers'
windows and PCI ring headroom before submitting further frames.
`AWDL_DATA_QUEUE_HIGH_WATER` records the deepest queue observed and
`AWDL_DATA_DROP_QUEUE_FULL` counts rejected packets.

A deterministic host test offered 24 bursts of 192 packets each. Build d16
rejected 1,621 of 4,608 packets when full. Build d17 submitted all 4,608 in
order, reaching 399 queued packets. In a separate test capped at 64 queued
packets, submission of 8,192 frames of 1,500 bytes took 7.673 simulated
seconds on d16 and 6.133 on d17. Both measurements end at the simulated
radio. End-to-end throughput requires a transfer on the installed pair.

Build 2.0.2d16 retries a missed Wi-Fi uplink Block Ack negotiation on beacons
from the associated AP. It allows three attempts and accepts a matching response
before enabling aggregation. For downlink it advertises the reorder window
the driver actually allocated. During sustained AirDrop traffic, the scheduler
preserves the earliest requested wakeup. Each known peer's successfully registered
IPv6 mapping is refreshed once per second or immediately on an address change.
Install the driver and OwlyAirLinkBridge from the same build.

Version 2.0.2d15 receives PCIe frames into 512 reusable coherent DMA buffers.
For each completed slot it validates the descriptor and copies the received frame into
an independently owned skb before returning the slot to the radio. This removes one
11,478-byte bounce-buffer copy per received frame.

[Download the previous 2.0.2d15 pair](https://github.com/Skensy/AirPort_RTW89/releases/tag/rtl8822ce-2.0.2d15).

On one RTL8822CE running macOS 26.7.3, six 64 MiB downloads from the local router
per build gave a median of 167.7 Mbit/s on 2.0.2d13 and 281.6 Mbit/s on 2.0.2d15
(+67.9%). Both sessions used channel 44 at 80 MHz. TX aggregation was active only
after reboot, so the comparison includes that change as well as the RX optimization.

The [2.0.2d13 release](https://github.com/Skensy/AirPort_RTW89/releases/tag/rtl8822ce-2.0.2d13) introduced the following changes. A directed scan for an Instant Hotspot drops stale cache records of the same SSID on other channels. The 802.11 header length includes the HT Control field. On 5 GHz an iPhone hotspot joins at 20 MHz, and a wide join that receives no unicast frame within the handshake timeout is retried at 20 MHz. The driver publishes handshake receive counters (`STA_HANDSHAKE_RX`) and PHY CRC counters in its logs.

Known limitation: with the iPhone locked and "Allow Others to Join" off, a 5 GHz
Instant Hotspot join can stop after association. In the recorded attempts the
iPhone sent no EAPOL frame. With the Personal Hotspot screen open on the
unlocked iPhone, every join completed. CoreWiFi requests a per-network private
station address through selector 483, which IO80211Family rejects on this system
("not recognized: 483 out of 417"). The driver therefore joins with its
hardware address.

The previous [2.0.2d9 pair](https://github.com/Skensy/AirPort_RTW89/releases/tag/rtl8822ce-2.0.2d9) remains available. The earlier
6/24 Mbit/s pair is in the [2.0.2d4 release](https://github.com/Skensy/AirPort_RTW89/releases/tag/rtl8822ce-2.0.2d4).

The unicast ladder starts at 6 Mbit/s. Each promotion needs 16 firmware ACKs
at the current rate for the same destination and channel. Signal thresholds for
24, 36, 48 and 54 Mbit/s are respectively −65, −60, −56 and −52 dBm. The
peer's signal sample and ACK evidence each expire after 750 ms. The radio
keeps separate observations for channels 6, 44 and 149 so it can resume a
validated rate when the phone returns to a channel. Discovery and multicast use 6 Mbit/s.
A firmware no-ACK triggers a one-second fallback. The scheduler estimates
airtime using the selected rate and retains the guard at both ends of the
shared availability window.

For a hardware comparison, send the same file in the same direction. Check
completion and elapsed time alongside changes in the driver's
`AWDL_DATA_TX_6M`, `AWDL_DATA_TX_24M`, `AWDL_DATA_TX_36M`,
`AWDL_DATA_TX_48M` and `AWDL_DATA_TX_54M` counters. These count submitted
data frames at each requested PHY rate. `AWDL_DATA_TX_CACHED_SIGNAL` counts
submissions using a recent observation from an earlier visit to the same
channel. AirDrop file throughput is measured
separately. The earlier audited pair is available in the
[2.0.2d2-audit1 release](https://github.com/Skensy/AirPort_RTW89/releases/tag/rtl8822ce-2.0.2d2-audit1).

On 24 November 2026, a Mac-to-iPhone upload with 2.0.2d5 sent 56.6 MB on
the AirDrop socket in 162 seconds before a connection reset. The observed
rate was 0.35 MB/s and 72% of submitted AWDL data frames used 6 Mbit/s.
In a host test with fresh feedback, a 44 → 149 → 44 channel change made
2.0.2d5 restart at 6 Mbit/s on return to 44. Version 2.0.2d6 resumed the
previously confirmed 54 Mbit/s on that channel. On hardware, the 2.0.2d6
AirDrop connection reset after 299 seconds and 86.3 MB of socket output. The firmware report queue reached
1,816 packets. Version 2.0.2d7 samples unicast feedback at most once per
16 ms and pairs each PCI completion with one of 64 firmware report tags.
A request expires after 500 ms even during continuous transmission.
In a host test with 1,500 consecutive missing reports spaced 16 ms apart,
at most 32 packets waited for feedback.

On the same RTL8822CE Mac and iPhone, 2.0.2d7 completed the 817,489,944-byte
video upload in 506.2 seconds (1.61 MB/s of file data). The iPhone returned
the final upload response. The sampled firmware report queue peaked at six
packets and the driver recorded zero report timeouts. Average outbound socket
throughput rose from 0.29 MB/s on 2.0.2d6 to 1.66 MB/s on 2.0.2d7.

The upstream source archive is included verbatim in `third_party/rtl8822ce`
with its original notices. This repository applies its Tahoe patches during
the build. [Upstream source snapshot](https://github.com/xnoah222/Realtek-AirPort-Family/tree/6475f144f9620d1679a788f0f49052d8f06b944a)

On macOS with the Xcode x86_64 toolchain, run `make rtl8822ce` or `make`.
It prepares the source, runs the radio and bridge regression tests, builds
both kexts, checks their pinned executable hashes and verifies the bridge
binding. Use `make rtl8822ce-source` to inspect the patched source in
`build/rtl8822ce-2.0.2d29/source/AirPort_RTW88`.

| Build output under `build/rtl8822ce-2.0.2d29/` | Mach-O UUID | SHA-256 of the signed executable |
| --- | --- | --- |
| `AirPort_RTW88-2.0.2d29.zip` | `D8AA8549-35D0-360F-9211-3E866DD849F5` | `771a094b9f6d538f6fca259c7b858f13c3eb675f1bc983d50b411108a93c5760` |
| `OwlyAirLinkBridge-rtl8822ce-2.0.2d29.zip` | `C99346E9-06C3-3637-8175-975C53B85C5E` | `351fdf019db6f528c6260da4945f22c45a970e3f12a163c1f577581fc12d3399` |

The working OpenCore configuration loads the bridge after Lilu and the driver
after IO80211FamilyLegacy. The corresponding EFI directory names are
`OwlyAirLinkBridge-RTW88-multicast.kext` and `AirPort_RTW88-AWDL-multicast.kext`.
The RTW89 installation instructions below apply to a separate family of cards.

#### Station Wi-Fi with the 2.0.2d2 multicast build

On 23 November 2026, one RTL8822CE running Tahoe 26.7.1 (25G241) and
`2.0.2d2-awdl-multicast` produced the following results on three networks.

| Network | Observed result |
| --- | --- |
| iliadbox, 5 GHz, channel 44, WPA2 Personal | After startup, automatic association completed in 3.6 s and IPv4 arrived after 12.6 s. The gateway answered four pings and HTTPS succeeded over Wi-Fi. |
| iPhone Personal Hotspot, 2.4 GHz, channel 6 | DHCP and an HTTPS request bound to the Wi-Fi interface succeeded. |
| TIM, multiple access points | The link came up for about four seconds and dropped before IPv4. Attempts on both bands failed to sustain a connection. Using the hardware MAC address also reproduced the drop. |

The driver executable was the same for all three tests. The access point,
channel and boot session varied across trials, so the cause of the TIM
disconnect remains open. These checks exercised ordinary Wi-Fi. Wireless
Continuity Camera remains unverified on this build.

#### RTL8822CU Bluetooth on Tahoe 26.7.1

On the internal USB radio `1358:C123`, the firmware loader published
`FirmwareLoaded = Yes` and `fw_name = rtl8822cu`. With the previous
internal-name override, bluetoothd selected `BCM_4350C2`, failed the
vendor command `Read Verbose Config Version Info` and restarted (reason 108).

For a hardware trial, merge each of the following plist fragments into
`IOKitPersonalities` in the indicated kext on a backed-up EFI:

| Fragment in `src/rtl8822ce/` | Destination |
| --- | --- |
| `BlueToolFixup-RTL8822CU.plist` | `BlueToolFixup.kext/Contents/Info.plist` |
| `RealtekBluetoothFirmware-RTL8822CU.plist` | `RealtekBluetoothFirmware.kext/Contents/Info.plist` |

When upgrading from 1.0.2d2, remove the three previous BlueToolFixup
personalities named `Realtek RTL8822CU internal Bluetooth` and
`Realtek RTL8822CU Bluetooth interface 0` / `1`. Keep the original
firmware personality `RealtekBluetoothFirmware_1358_c123`. The new device
personality presents vendor ID `0A12` and the product name `Bluetooth Radio`
to Tahoe. The additional firmware match checks for the original-vendor marker
to handle either driver match order. The vendor-ID approach has been
[reported on a different Tahoe Bluetooth controller](https://github.com/So1jon/Hackintosh-Lenovo-Ideapad-3-15IML05#73-fix).

After reboot, verify that the USB device still has `FirmwareLoaded = Yes`,
that System Information reports a powered controller with a valid address,
and that discovery and pairing work. Test sleep/wake and AirDrop separately.
To roll back, restore both previous Info.plist files together.

With these personalities, Tahoe 26.7.1 reported a powered RTL8822CU as
`THIRD_PARTY_DONGLE` with a valid address. For an AirDrop trial using the
standalone BroadTek 0.2.0 release, enable it after Lilu and add its
plugin-specific `-broadtekbeta` boot argument. The release declares Darwin
22 through 24 in its [Lilu configuration](https://github.com/FranciumOS-org/BroadTek/blob/2654ad368f39e833b03fd521b877a116dd015e00/src/plugin/kern_start.cpp#L11-L30).
Tahoe uses Darwin 25. After reboot, check `broadtek-patcher-ran` and
`broadtek-hooks` in IORegistry, then test a transfer in each direction.

## What works

- **Networks:** WPA3, WPA2 (Personal and Enterprise), open, phone hotspots.
- **Speed:** Wi-Fi 6, up to 80 MHz (about 500 Mb/s measured). The driver
  prefers a network's 5 GHz side when its signal is good.
- **6 GHz and Wi-Fi 7** on the cards that have them (new, untested on hardware).
- Wi-Fi menu, saved networks, scanning, restart and shutdown.
- **AirDrop, both ways, and Handoff** (new in 0.7.0, on by default), with
  RTLAirLink's AWDL. Working on an RTL8852BE on macOS Tahoe 26.7.3: the iPhone
  lists the Mac, transfers go both ways, and Handoff works. While joined to a
  network on another channel, the card visits AirDrop's channel (6, 44 or
  149) in between. Not on the RTL8851BE or RTL8852AE, which have no channel
  contexts for it. `-owlyeb1off` turns it off.
- **BroadTek.kext comes with it and is needed for AirDrop from an iPhone and
  for Handoff.** It is a separate Lilu plugin for the Bluetooth side
  ([BroadTek](https://github.com/FranciumOS-org/BroadTek), see
  [below](#broadtek)); without it the iPhone never lists the Mac.
- **160 and 320 MHz** channels where card and network both have them (untested on hardware).

**Not yet:** Instant Hotspot, Apple Watch unlock, Sidecar over Wi-Fi, iPhone
Mirroring (needs Apple's Secure Enclave, which a Hackintosh does not have),
Wi-Fi 7 multi-link. Sleep and wake are untested.

Tested on macOS Sequoia 15 and Tahoe 26.

## Requirements

- A Hackintosh booting with **OpenCore**, with **Lilu**.
- `Misc -> Security -> SecureBootModel` set to `Disabled` (the installer can do this).
- The **old Wi-Fi stack**, which macOS needs for this driver. Download all
  three (each link is a zip with the kext inside):
  - [IOSkywalkFamily.kext](https://github.com/dortania/OpenCore-Legacy-Patcher/raw/d9604c36a432eaf243ea18659ff4d208187452d7/payloads/Kexts/Wifi/IOSkywalkFamily-v1.2.0.zip)
  - [IO80211FamilyLegacy.kext](https://github.com/dortania/OpenCore-Legacy-Patcher/raw/d9604c36a432eaf243ea18659ff4d208187452d7/payloads/Kexts/Wifi/IO80211FamilyLegacy-v1.0.0.zip)
  - [AMFIPass.kext](https://github.com/dortania/OpenCore-Legacy-Patcher/raw/d9604c36a432eaf243ea18659ff4d208187452d7/payloads/Kexts/Acidanthera/AMFIPass-v1.4.1-RELEASE.zip)

  They come from OpenCore Legacy Patcher; they are Apple's and Dhinak G's, so
  this project does not include them.

## Installing

1. **Back up:** copy your OpenCore EFI to a USB stick and check it boots.
2. Download the three kexts above and unzip them into your **Downloads** folder.
3. Download `AirPort_RTW89-<version>.zip` from
   [Releases](https://github.com/FranciumOS-org/Airport_RTW89/releases) and unzip it.
4. Run the **Kext Installer** that comes with it:
   - **macOS:** double-click `Kext Installer.command` (first time: right-click -> Open).
   - **Windows:** double-click `Kext Installer.cmd`.
   - **Linux:** `sh "Kext Installer.sh"`.

   It finds your `config.plist`, shows what it will change, and asks before
   doing anything. Your old config is saved as `config.plist.pre-airport-rtw89`.
   If Python is missing, it offers to install it.
5. Restart. Wi-Fi shows up in the menu bar within about 30 seconds.

To **update**, run the Kext Installer from the new release.

<details>
<summary><b>Installing by hand</b></summary>

1. Copy `AirPort_RTW89.kext` and the three kexts into `EFI/OC/Kexts`.
2. Delete `IO80211FamilyLegacy.kext/Contents/PlugIns/AirPortBrcmNIC.kext`
   (it is for Broadcom cards).
3. In ProperTree, run **OC Snapshot**, then check the order in
   `Kernel -> Add`. It must be: Lilu, IOSkywalkFamily, IO80211FamilyLegacy,
   AMFIPass, AirPort_RTW89, then its plugin
   `AirPort_RTW89.kext/Contents/PlugIns/AirPortRTW89Front.kext`. Move entries
   if Snapshot put them elsewhere.
4. Add to `Kernel -> Block`: `Identifier` `com.apple.iokit.IOSkywalkFamily`,
   `Strategy` `Exclude`, `Arch` `x86_64`, `MinKernel` `23.0.0`, `Enabled` true.
5. Set `Misc -> Security -> SecureBootModel` to `Disabled`.
6. On macOS Tahoe, add `-amfipassbeta` to `boot-args`.
7. If the same EFI also boots Ventura or older, give the four kexts
   `MinKernel` `23.0.0`.
8. For AirDrop: copy `OwlyAirLinkBridge.kext` out of
   `AirPort_RTW89.kext/Contents/PlugIns` into `EFI/OC/Kexts` and add it right
   after Lilu, and add BroadTek as in [BroadTek](#broadtek).

</details>

## BroadTek

AirDrop from an iPhone and Handoff need the Mac's Bluetooth LE adverts, and
on a non-Apple Bluetooth controller macOS sends them without the Mac's
private address, so the iPhone ignores them.
[BroadTek](https://github.com/FranciumOS-org/BroadTek) (a Lilu plugin, MIT
licence; `BroadTek.kext` is in the release zip next to `AirPort_RTW89.kext`) adds that
address to each advert set, and lets bluetoothd start advertising at all. The
Kext Installer copies it and adds it to `config.plist` with the boot-arg
`-broadtekp2poff` (which keeps it from hooking the same function as the
AirDrop bridge). By hand: copy it to `EFI/OC/Kexts`, add it to
`Kernel -> Add` right after Lilu, and add `-broadtekp2poff` to `boot-args`.

- It works on the HCI stream, not on any one chip, and was tested with the
  RTL8852BE's Bluetooth (RealtekBluetoothFirmware) and BlueToolFixup.
- Its patch for bluetoothd is made for macOS Tahoe 26.7.x; on other versions
  it may not apply, and then iPhones will not list the Mac.
- `-broadtekoff` turns it off; `-broadtekadvaddroff` keeps it loaded without
  changing the adverts.

## Troubleshooting

- **macOS does not start:** boot from your backup USB stick, then remove the
  kexts or restore `config.plist.pre-airport-rtw89`.
- **WPA3 causes trouble:** add the boot-arg `-rtw89nowpa3`.
- **Collect logs for a report:** download the tools zip
  (`AirPort_RTW89-<version>-tools.zip`) and run `sudo tools/collect_logs.sh`.
  It makes one zip with the driver's and macOS's Wi-Fi logs. Passwords are
  never included and MAC addresses are shortened, but network names can
  appear, so check before posting publicly.
- `tools/rtw89ctl status` (from the tools zip) shows the connection, channel and speed.

## Reporting

Open an issue at <https://github.com/FranciumOS-org/Airport_RTW89/issues>
with your card, macOS version and the log zip. [TESTING.md](TESTING.md) lists
what to try.

## Building

On macOS with the Command Line Tools:

```sh
make fetch-firmware   # once: Realtek's firmware, from linux-firmware
make release          # build/release/AirPort_RTW89-<version>.zip and the tools zip
```

The build runs the driver's tests in userspace first (`make hosttest`). To
install a build on this machine: `sudo efi/install.sh` (see
[efi/README.md](efi/README.md)).

| Path | What |
|---|---|
| `src/kext/`, `src/front/` | The kext: PCI device and macOS Wi-Fi interface |
| `src/compat_rtw89/`, `src/compat/` | The Linux parts rtw89 needs, written for macOS (association, WPA2/WPA3, data path) |
| `third_party/` | Linux rtw89, Linux 802.11 headers, hostap and Mbed TLS (for WPA3), unmodified |
| `installer/`, `efi/` | The Kext Installer and the shell installer |
| `tools/` | `rtw89ctl`, the log collector, the tests |

## Licence

GPL-2.0 ([LICENSE](LICENSE)). Vendored code keeps its own licence: Linux rtw89
GPL-2.0 OR BSD-3-Clause, hostap BSD-3-Clause, Mbed TLS Apache-2.0 OR
GPL-2.0-or-later. The kext includes Realtek's firmware, redistributed under
[firmware/LICENCE.rtlwifi_firmware.txt](firmware/LICENCE.rtlwifi_firmware.txt).
See [CREDITS.md](CREDITS.md).
