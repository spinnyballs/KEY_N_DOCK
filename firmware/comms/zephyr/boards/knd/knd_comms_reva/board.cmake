# Flash over SWD (J_SWD_C). The Raspberry Pi OpenOCD has target/nordic/nrf52.cfg.
board_runner_args(jlink "--device=nRF52840_xxAA" "--speed=4000")
board_runner_args(openocd "--cmd-pre-init=source [find target/nordic/nrf52.cfg]")
include(${ZEPHYR_BASE}/boards/common/nrfutil.board.cmake)
include(${ZEPHYR_BASE}/boards/common/jlink.board.cmake)
include(${ZEPHYR_BASE}/boards/common/openocd-nrf5.board.cmake)
