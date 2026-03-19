/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * cx6_test_stubs.h — Host-based unit-test harness for the ConnectX-6 Dx
 *                    Zephyr RTOS Ethernet driver.
 *
 * Provides:
 *   - A fake 8 KiB MMIO region (fake_bar0) for register-level tests.
 *   - Helpers to program init-segment fields, simulate command completions,
 *     and inject CQEs / EQEs into the fake hardware model.
 *   - Lightweight assertion macros and a test-suite framework compatible
 *     with Parasoft C/C++test and standalone GCC 13 builds.
 *
 * Build:  gcc-13 -std=c11 -Wall -Wextra -Wpedantic
 */

#ifndef CX6_TEST_STUBS_H
#define CX6_TEST_STUBS_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ================================================================== */
/*  Error codes (POSIX / Zephyr compatible)                           */
/* ================================================================== */

#ifndef EINVAL
#define EINVAL      22
#endif
#ifndef ENODEV
#define ENODEV      19
#endif
#ifndef ETIMEDOUT
#define ETIMEDOUT  110
#endif
#ifndef EIO
#define EIO          5
#endif
#ifndef EPROTO
#define EPROTO      71
#endif
#ifndef ENOBUFS
#define ENOBUFS    105
#endif
#ifndef ENOMEM
#define ENOMEM      12
#endif
#ifndef ENOSPC
#define ENOSPC      28
#endif
#ifndef EAGAIN
#define EAGAIN      11
#endif
#ifndef ENOTSUP
#define ENOTSUP     95
#endif
#ifndef ENETDOWN
#define ENETDOWN   100
#endif

/* ================================================================== */
/*  Kconfig defaults for test builds (small rings for speed)          */
/* ================================================================== */

#ifndef CONFIG_ETH_CX6_DX_TX_RING_SIZE
#define CONFIG_ETH_CX6_DX_TX_RING_SIZE   16
#endif
#ifndef CONFIG_ETH_CX6_DX_RX_RING_SIZE
#define CONFIG_ETH_CX6_DX_RX_RING_SIZE   16
#endif
#ifndef CONFIG_ETH_CX6_DX_CQ_RING_SIZE
#define CONFIG_ETH_CX6_DX_CQ_RING_SIZE   32
#endif
#ifndef CONFIG_ETH_CX6_DX_EQ_RING_SIZE
#define CONFIG_ETH_CX6_DX_EQ_RING_SIZE   16
#endif
#ifndef CONFIG_ETH_CX6_DX_CQ_SIZE
#define CONFIG_ETH_CX6_DX_CQ_SIZE        32
#endif
#ifndef CONFIG_ETH_CX6_DX_EQ_SIZE
#define CONFIG_ETH_CX6_DX_EQ_SIZE        16
#endif
#ifndef CONFIG_ETH_CX6_DX_FW_PAGES_MAX
#define CONFIG_ETH_CX6_DX_FW_PAGES_MAX    4
#endif
#ifndef CONFIG_ETH_CX6_DX_TX_BUF_SIZE
#define CONFIG_ETH_CX6_DX_TX_BUF_SIZE   1600
#endif
#ifndef CONFIG_ETH_CX6_DX_RX_BUF_SIZE
#define CONFIG_ETH_CX6_DX_RX_BUF_SIZE   1600
#endif
#ifndef CONFIG_ETH_CX6_DX_INIT_TIMEOUT_MS
#define CONFIG_ETH_CX6_DX_INIT_TIMEOUT_MS 5000
#endif
#ifndef CONFIG_ETH_CX6_DX_CMD_TIMEOUT_MS
#define CONFIG_ETH_CX6_DX_CMD_TIMEOUT_MS 10000
#endif
#ifndef CONFIG_ETH_CX6_DX_POLL_BUDGET
#define CONFIG_ETH_CX6_DX_POLL_BUDGET     32
#endif

/* ================================================================== */
/*  Fake MMIO region (8 KiB — matches minimum BAR0 size)             */
/* ================================================================== */

#define CX6_FAKE_BAR0_SIZE  UINT32_C(8192)

extern uint8_t fake_bar0[CX6_FAKE_BAR0_SIZE];

/* ================================================================== */
/*  Init-segment helpers                                              */
/* ================================================================== */

/**
 * Write firmware revision and command-interface revision into the fake
 * BAR0 init segment.  Values are stored big-endian, matching HW.
 */
void cx6_test_set_init_seg(uint16_t fw_major, uint16_t fw_minor,
                           uint16_t fw_sub,   uint16_t cmdif_rev);

/**
 * Set or clear the "initializing" bit (bit 31 of register at 0x1FC).
 */
void cx6_test_set_initializing(bool initializing);

/* ================================================================== */
/*  Command-completion simulation                                     */
/* ================================================================== */

/**
 * Simulate firmware completing a command in the given slot by writing
 * output data, setting delivery/command status, and handing ownership
 * back to software.
 *
 * @param slot_ptr       Pointer to the 64-byte command slot buffer.
 * @param out_data       Output inline data (may be NULL).
 * @param out_data_len   Bytes to copy (max 16).
 * @param delivery_status  Transport delivery status (0 = OK).
 * @param cmd_status       Firmware command status (0 = OK).
 */
void cx6_test_complete_cmd(uint8_t *slot_ptr,
                           const void *out_data, size_t out_data_len,
                           uint8_t delivery_status, uint8_t cmd_status);

/* ================================================================== */
/*  CQE injection                                                     */
/* ================================================================== */

/**
 * Write a CQE into a CQE buffer with the specified fields.
 *
 * @param cqe_buf       Pointer to a 64-byte CQE buffer.
 * @param opcode        CQE opcode (upper nibble of byte 60).
 * @param qpn           Queue Pair Number.
 * @param wqe_counter   WQE counter value.
 * @param byte_count    Transfer byte count.
 * @param owner         Owner bit value (0 or 1).
 */
void cx6_test_inject_cqe(uint8_t *cqe_buf, uint8_t opcode, uint32_t qpn,
                         uint16_t wqe_counter, uint32_t byte_count,
                         uint8_t owner);

/* ================================================================== */
/*  EQE injection                                                     */
/* ================================================================== */

/**
 * Write an EQE into a 64-byte EQE buffer.
 *
 * @param eqe_buf       Pointer to a 64-byte EQE buffer.
 * @param event_type    Event type code.
 * @param sub_type      Event sub-type.
 * @param owner         Owner bit value (0 or 1).
 */
void cx6_test_inject_eqe(uint8_t *eqe_buf, uint8_t event_type,
                         uint8_t sub_type, uint8_t owner);

/* ================================================================== */
/*  Global reset                                                      */
/* ================================================================== */

/** Zero the fake BAR0 and reset all test state.  Call before each test. */
void cx6_test_reset_all(void);

/* ================================================================== */
/*  Test pass / fail tracking                                         */
/* ================================================================== */

extern uint32_t g_test_pass_count;
extern uint32_t g_test_fail_count;

/* ================================================================== */
/*  Assertion macros                                                  */
/* ================================================================== */

#define TEST_ASSERT_EQUAL(expected, actual)                             \
    do {                                                               \
        if ((expected) != (actual)) {                                  \
            (void)fprintf(stderr,                                      \
                "  FAIL: %s:%d: expected %ld, got %ld\n",             \
                __FILE__, __LINE__,                                    \
                (long)(expected), (long)(actual));                     \
            g_test_fail_count++;                                       \
        } else {                                                       \
            g_test_pass_count++;                                       \
        }                                                              \
    } while (0)

#define TEST_ASSERT_NOT_EQUAL(unexpected, actual)                      \
    do {                                                               \
        if ((unexpected) == (actual)) {                                \
            (void)fprintf(stderr,                                      \
                "  FAIL: %s:%d: did not expect %ld\n",                \
                __FILE__, __LINE__, (long)(actual));                   \
            g_test_fail_count++;                                       \
        } else {                                                       \
            g_test_pass_count++;                                       \
        }                                                              \
    } while (0)

#define TEST_ASSERT_TRUE(expr)                                         \
    do {                                                               \
        if (!(expr)) {                                                 \
            (void)fprintf(stderr,                                      \
                "  FAIL: %s:%d: expression is false\n",               \
                __FILE__, __LINE__);                                   \
            g_test_fail_count++;                                       \
        } else {                                                       \
            g_test_pass_count++;                                       \
        }                                                              \
    } while (0)

#define TEST_ASSERT_FALSE(expr)                                        \
    do {                                                               \
        if ((expr)) {                                                  \
            (void)fprintf(stderr,                                      \
                "  FAIL: %s:%d: expression is true\n",                \
                __FILE__, __LINE__);                                   \
            g_test_fail_count++;                                       \
        } else {                                                       \
            g_test_pass_count++;                                       \
        }                                                              \
    } while (0)

/* ================================================================== */
/*  Test-suite framing macros                                         */
/* ================================================================== */

#define TEST_SUITE_BEGIN(name)                                         \
    do {                                                               \
        (void)printf("=== Test Suite: %s ===\n", (name));             \
    } while (0)

#define TEST_SUITE_END(name)                                           \
    do {                                                               \
        (void)printf("=== End: %s ===\n\n", (name));                  \
    } while (0)

#define TEST_BEGIN(name)                                               \
    do {                                                               \
        cx6_test_reset_all();                                          \
        (void)printf("  [RUN ] %s\n", (name));                        \
    } while (0)

#define TEST_END(name)                                                 \
    do {                                                               \
        (void)printf("  [DONE] %s\n", (name));                        \
    } while (0)

/* ================================================================== */
/*  Test-suite runner declarations                                    */
/* ================================================================== */

uint32_t run_pcie_tests(void);
uint32_t run_device_tests(void);
uint32_t run_queue_tests(void);
uint32_t run_interrupt_tests(void);
uint32_t run_eth_tests(void);

#ifdef __cplusplus
}
#endif

#endif /* CX6_TEST_STUBS_H */
