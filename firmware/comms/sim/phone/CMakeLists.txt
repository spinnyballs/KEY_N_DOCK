cmake_minimum_required(VERSION 3.20.0)
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(knd_sim_phone)

target_include_directories(app PRIVATE ../common)
target_sources(app PRIVATE src/main.c ../common/host.c)
zephyr_include_directories(${BSIM_COMPONENTS_PATH}/libUtilv1/src ${BSIM_COMPONENTS_PATH}/libPhyComv1/src)
