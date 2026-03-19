# SPDX-License-Identifier: Apache-2.0
# ConnectX-6 Dx Ethernet Driver for Zephyr RTOS
# Clean-room implementation - MISRA C:2023 compliant
cmake_minimum_required(VERSION 3.20.0)

find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(cx6_driver C)

target_sources(app PRIVATE src/main.c)

# Driver sources (conditionally compiled via CONFIG_ETH_CX6_DX)
target_sources_ifdef(CONFIG_ETH_CX6_DX app PRIVATE
    drivers/ethernet/cx6/cx6_pcie.c
    drivers/ethernet/cx6/cx6_device.c
    drivers/ethernet/cx6/cx6_queue.c
    drivers/ethernet/cx6/cx6_interrupt.c
    drivers/ethernet/cx6/cx6_eth.c
)

target_include_directories(app PRIVATE drivers/ethernet/cx6)
