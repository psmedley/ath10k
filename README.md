# Ath10k wifi drivers for OS/2 and ArcaOS (MAC32 branch)

> **This branch is the pure 32-bit MAC32 port** of the driver (`ATH10K32.OS2`), for the OS2TCPIP project's MAC32 interface
> (draft 0.6, interface 1.2). It needs **OS2TCPIP 1.0.0.17** (1.0.0.15/.16 refuse a Wi-Fi card) and, for the firmware files,
> the **test `PROTMAN.OS2` from `MAC32-firmware-test.zip`** (firmware loading is planned for the stack's 1.0.0.18; keep a copy of
> the original `PROTMAN.OS2`). It has **not been tested on hardware yet**.
> Differences from `main`: the driver is not an NDIS 2 MAC any more (the stack registers it itself through `\DEV\MAC32$`), but
> `bin\ATH10K32.NIF` is still used by NAPS/MPTS to install and configure it; the firmware is read by PROTMAN from
> `ATH10K\` beside the driver (no `STARTUP.CMD` lines needed with the test PROTMAN); MSI is used when ACPI.PSD offers it; no
> Resource Manager registration (MAC32 has no service for it). See [BUILD.md](BUILD.md).

A native driver for Qualcomm Atheros **ath10k**-family PCIe 802.11ac WiFi adapters on OS/2 and ArcaOS. It is a port of the Linux ath10k driver;
the chips below are the ones supported so far, and more ath10k chips are planned:

| Card | PCI ID | Status |
|---|---|---|
| QCA6174 (hw3.x; Killer 1525/1535, Dell DW1820 and many laptop M.2 cards) | `168C:003E` | working |
| QCA9377 (hw1.0 / 1.1, 1x1) | `168C:0042` | working (one report, see below) |

It has the same shape as the OS2World [RTL88EU / RTL8821AU drivers](https://github.com/OS2World/DRV-NET-RTLUSBWifi),
whose OS/2 plumbing it reuses:

* a **GenMAC-compatible device** (`\DEV\WRND32$`, DosDevIOCtl category 99h OID GET/SET), so the ArcaOS
  **Wireless LAN Monitor** (XWLAN) and `wpa_supplicant` can drive it, and
* a **MAC32 MAC** (`mac32_card`, `DriverName = WRND32$`), so the OS/2 TCP/IP stack binds to it as `lanN`.

The chip side is a port of the Linux **ath10k** driver (PCI bus, copy engines, BMI, HTC, WMI-TLV, HTT). It is a pure
32-bit LX physical device driver (with the MAC32 template's small 16-bit header) built with Open Watcom 2.0 and JWasm; no IBM DDK is needed.

## What works

Tested on ArcaOS (SMP kernel):

* QCA6174 in a Dell Latitude 7390 2-in-1: scan (2.4 and 5 GHz), WPA2-PSK join with `wpa_supplicant`, DHCP and static IP,
  HT20/HT40/VHT80 on 5 GHz, up to about 8.5 MB/s from a wired server.
* QCA9377 in a Lenovo Miix 510-12ISK (issue #1, thanks to the reporter): works with no source change; scan on both bands,
  WPA2-PSK, DHCP, ping, ssh; 1 spatial stream, about 2.5-3 MB/s on a strong link. See `docs/TESTING.md` section 19.

Not done: WPA3 (SAE), WPA1/TKIP/WEP, 160 MHz, power save (turned off), roaming, AP mode. Other ath10k chips (QCA988x, QCA9984,
QCA99x0, ...) use other firmware protocols and need more work. See [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) and
[docs/NEXT.md](docs/NEXT.md).

## Install

1. Copy `bin\ATH10K32.OS2` and `bin\ATH10K32.NIF` to `C:\IBMCOM\MACS`.
2. Firmware: copy the whole `bin\firmware\QCA6174` and `bin\firmware\QCA9377` folders (or just the one for your card; the files are also
   in linux-firmware) to `C:\IBMCOM\MACS\ATH10K\`, giving `ATH10K\QCA6174\` and `ATH10K\QCA9377\` beside the driver. The driver picks
   the folder of the card it finds, so the two sets cannot be mixed up; files placed directly in `ATH10K\` are used if the
   card's folder lacks them. PROTMAN reads them at boot (`FWDIR` in PROTOCOL.INI changes the `ATH10K` name). With a PROTMAN that cannot do
   that, add the two `copy /b ... \DEV\WRND32$` lines of `install\STARTUP.CMD.example` to `STARTUP.CMD` instead.
3. Run NAPS or MPTS and add the Adapter and TCPIP protocol (this writes the `[ATH10K32_NIF]` section and the `DEVICE=` line; compare with
   `install\PROTOCOL.INI.example`). `NETADDRESS` is optional when the firmware loads at boot: the card's own address is read before the stack binds. Without a started card the driver makes up a locally administered address.
4. Reboot. `copy \DEV\WRND32$ con` prints the driver state; `echo up > \DEV\WRND32$` retries a failed start and `echo scan > \DEV\WRND32$` scans, with progress on COM1.

## PROTOCOL.INI settings (`[ATH10K32_NIF]`)

| Setting | Meaning |
|---|---|
| `NETADDRESS = "xxxxxxxxxxxx"` | Optional MAC address override (12 hex digits). Optional; the hardware MAC is read from the card at boot. |
| `CHANNEL = n` | Join only an access point whose primary channel is `n` (for example to prefer 5 GHz). |
| `MAXWIDTH = 20 \| 40 \| 80` | Widest channel to use (default 80). |
| `FWDIR = name` | Folder beside the driver that holds the `QCA6174` and `QCA9377` firmware folders (default `ATH10K`). |
| `MSI = 0` | Do not use an MSI interrupt (default: MSI if ACPI.PSD offers one, else the legacy line). |
| `IRQ = n` | Interrupt line to use if the BIOS wrote a wrong one into the card (legacy line only). |
| `LANNUM = n` | The interface number of this MAC for the supplicant (default 1). |
| `DEDUP = ON` | Drop IPv4 frames identical to one of the last 64 delivered (works around networks that deliver every packet twice). Off by default. |

## Notes

* When benchmarking, download from the server's LAN address, not its public name: a router that loops traffic back
  (NAT loopback) can deliver every packet twice and look like a slow driver (`docs/TESTING.md` section 15).
* WPA3-only networks do not work (no SAE); a WPA3 transition-mode SSID joins as WPA2-PSK.
* The driver picks the strongest access point with the matching SSID; use `CHANNEL` to steer it.
* Status values, beeps (`/B`) and test steps: [docs/TESTING.md](docs/TESTING.md).

## Building

Linux (cross): put Open Watcom 2.0 `binl64` on the `PATH`, set `WATCOM`, then `make -C src`; the result is `src/ATH10K32.OS2`.
OS/2: `src\build.cmd`. See [BUILD.md](BUILD.md) for the flags and the LX layout.

## Licence

GPL-2.0-only (`COPYING`). The OS/2 plumbing derives from the OS2World RTL88EU driver (GPL-2.0-only); the chip
code is ported from Linux ath10k (ISC). The firmware files are Qualcomm Atheros binaries under the linux-firmware licence.
See [PROVENANCE.md](PROVENANCE.md).
