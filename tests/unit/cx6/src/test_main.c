/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * test_main.c — Main test runner for ConnectX-6 Dx driver unit tests.
 *
 * Calls each test suite, accumulates pass/fail counts, and reports the
 * aggregate result.
 *
 * Build:  gcc-13 -std=c11 -Wall -Wextra -Wpedantic
 */

#include "cx6_test_stubs.h"

int main(void)
{
    uint32_t total_pass = 0U;
    uint32_t total_fail = 0U;
    uint32_t suite_pass = 0U;

    (void)printf("========================================\n");
    (void)printf(" ConnectX-6 Dx Driver Unit Tests\n");
    (void)printf("========================================\n\n");

    /* --- PCIe tests --- */
    g_test_pass_count = 0U;
    g_test_fail_count = 0U;
    suite_pass = run_pcie_tests();
    (void)suite_pass;
    total_pass += g_test_pass_count;
    total_fail += g_test_fail_count;

    /* --- Device tests --- */
    g_test_pass_count = 0U;
    g_test_fail_count = 0U;
    suite_pass = run_device_tests();
    (void)suite_pass;
    total_pass += g_test_pass_count;
    total_fail += g_test_fail_count;

    /* --- Queue tests --- */
    g_test_pass_count = 0U;
    g_test_fail_count = 0U;
    suite_pass = run_queue_tests();
    (void)suite_pass;
    total_pass += g_test_pass_count;
    total_fail += g_test_fail_count;

    /* --- Interrupt tests --- */
    g_test_pass_count = 0U;
    g_test_fail_count = 0U;
    suite_pass = run_interrupt_tests();
    (void)suite_pass;
    total_pass += g_test_pass_count;
    total_fail += g_test_fail_count;

    /* --- Ethernet tests --- */
    g_test_pass_count = 0U;
    g_test_fail_count = 0U;
    suite_pass = run_eth_tests();
    (void)suite_pass;
    total_pass += g_test_pass_count;
    total_fail += g_test_fail_count;

    /* --- Summary --- */
    (void)printf("========================================\n");
    (void)printf(" Results:  %u passed,  %u failed\n", total_pass, total_fail);
    (void)printf("========================================\n");

    return (total_fail > 0U) ? 1 : 0;
}
