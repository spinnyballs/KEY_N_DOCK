# FatFs (third party)

FatFs R0.15a by ChaN, <http://elm-chan.org/fsw/ff/>, BSD-style 1-clause licence (see `LICENSE.txt`).
Used by the RP2040 Dock for the microSD card (FAT32 only, decision R6).

Files copied unchanged from `ff15a.zip` except `ffconf.h`, where only the lines marked `KND` differ:
`FF_CODE_PAGE 437`, `FF_USE_LFN 1`, `FF_MAX_LFN 64`, `FF_FS_TINY 1`.
The disk glue (`disk_*`, `get_fattime`) is in `firmware/dock/target/rp2040/sd_card.cpp`.
