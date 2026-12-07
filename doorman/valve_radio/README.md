# Valve VR Radio, synced build (NekoVR receivers)

`valve_vr_radio_1619830293.bin`: Valve's radio application ("gd", USB product "Valve VR Radio") in the build that
NekoVR's synced receivers ship with. Radio 1 drives the receiver's sync line and the others follow it (the `HW mas`
/ `HW slv` paths). It's what openhouse puts back when a synced receiver's radio is restored to stock. SteamVR only
carries the 2019 builds (`drivers/indexhmd/resources/firmware/radio/gd_*_dfu.zip`), which have no sync.

| | |
|---|---|
| version | 1619830293 (`0x608CA615`, 2021-05-01), also at image offset `0x1E4` |
| address | `0x26000` (S140 6.1.1 below it, Valve's bootloader at `0xE0000`) |
| size | 172672 bytes |
| SHA-256 | `0b74f94cc62a24ba079433cbb0264e33015210f7ffe4edf913887d8624dd52dd` |

Permission given by the creator of NekoVR Receivers. Only used for restoring the devices to original functionality
