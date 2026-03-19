# SPDX-License-Identifier: Apache-2.0
cmake_minimum_required(VERSION 3.20.0)
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(cx6_unit_tests)
target_sources(app PRIVATE
    src/test_main.c
    src/test_cx6_pcie.c
    src/test_cx6_device.c
    src/test_cx6_queue.c
    src/test_cx6_interrupt.c
    src/test_cx6_eth.c
    stubs/cx6_test_stubs.c
)
target_include_directories(app PRIVATE
    include
    ${CMAKE_CURRENT_SOURCE_DIR}/../../../drivers/ethernet/cx6
)
