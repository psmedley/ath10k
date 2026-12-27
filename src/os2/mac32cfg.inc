; mac32cfg.inc - ATH10K32.OS2's settings for mac32hdr.asm (0BSD): the device name (the GenMAC device of the
; Wireless LAN Monitor and wpa_supplicant, and the module name in PROTOCOL.INI's DriverName), and the firmware files:
; INIT reads the files that mac32_card.fw_name names and hands them to PROTMAN (OS2TCPIP 1.0.0.18; a test PROTMAN before).
MAC32_DEVNAME   equ     <'WRND32$ '>
MAC32_FIRMWARE  equ     1
