cmake_minimum_required(VERSION 3.20.0)
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(knd_sim_stranger)

# ${ZEPHYR_BASE}/subsys/bluetooth: src/main.c replaces the stack's own answer
# to "please encrypt", which needs one of its private headers.
target_include_directories(app PRIVATE ../common ${ZEPHYR_BASE}/subsys/bluetooth)
target_sources(app PRIVATE src/main.c ../common/host.c)
zephyr_include_directories(${BSIM_COMPONENTS_PATH}/libUtilv1/src ${BSIM_COMPONENTS_PATH}/libPhyComv1/src)
