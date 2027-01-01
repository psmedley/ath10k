# Next steps (speed)

State: HT20 on 5 GHz, ~3 MB/s download (same as the RTL8821 USB driver); wired reference 15 MB/s.

## 1. Block ack - probably already done by the firmware

ath10k does not send ADDBA responses itself: the firmware answers the AP's ADDBA request and reports it to the host
with an HTT RX_ADDBA message; with `RX_FULL_REORDER` (service bit 65, set here) the firmware also reorders and the
host receives in-order indications. TX aggregation is firmware-offloaded too (ath10k denies mac80211 TX aggregation).
Evidence in the status text: about 4 frames per RX indication (`RXFRM / RXIND`) points to aggregation already working.

Check with the new `T2H=` status line (HTT message counts by type, hex): type 5 = RX_ADDBA, 6 = RX_DELBA,
0x12 = RX_IN_ORD_PADDR_IND. If type 5 is non-zero the firmware negotiates block ack on its own and nothing is needed.

## 2. Wider channels (the real next gain)

- Parse the AP's HT Operation (id 61: secondary channel offset, STA channel width) and VHT Operation (id 192: width,
  centre frequency segment 0) from the beacon (already in `net_t.ie`).
- vdev start channel: `band_center_freq1`, mode HT40 (6/7) or VHT80 (10), flags HT40_PLUS for `+` secondary.
- Association request: HT caps with the 40 MHz bit, VHT capabilities element (id 191) and operating mode; peer assoc:
  flags 40MHZ/80MHZ/VHT, `peer_vht_caps`, VHT rate set from the AP's VHT MCS map, phymode VHT80 (10).
- A VHT STA must handle 80 MHz PPDUs from the AP, so join VHT only together with the 80 MHz channel.

## 3. Other

- The 82 ms worst-case interrupt-to-task delay (`irq2hook max`); reconnect/reboot stability; 2.4 GHz with HT;
  pin the AP/band from the monitor.

## MAC32 branch: open points

* Untested on hardware. First test: OS2TCPIP 1.0.0.17 with the test PROTMAN.OS2 (firmware files), `DEVICE=` after PROTMAN, boot,
  read the log (`m32log`) and `copy \DEV\WRND32$ con` (shows `MSI=`).
* Firmware: named by `fw_name` (`ATH10K\QCA6174\` or `ATH10K\QCA9377\` by PCI ID, then `ATH10K\` for a file that did not come), taken with `file_get` in `mac32_init`, copied into the driver's
  blobs and given back with `file_free`; the card starts in `mac32_init`. Sizes: 4 MB per file is enough (firmware-6.bin about 0.7 MB).
  Nothing is needed again after `mac32_init`. Without `file_get` (older PROTMAN) the `copy /b` method still works.
* MSI: `irq_attach_msi` first (card masked before), then `irq_attach` if it answers -1; `MSI = 0` forces the line. First real-hardware report pending.
* The lan number is not exposed to a MAC; `LANNUM` (default 1) stands in. A MAC32 service for it would remove the setting.
* The address may be filled in as late as `open` (1.0.0.17); the firmware's own address is therefore adopted until the first open.
* Stack depth: receive is flushed once at the end of a defer pass, at most 256 frames; the defer's stack use is not measured yet.
