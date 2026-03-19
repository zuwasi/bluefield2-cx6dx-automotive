/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * test_cx6_interrupt.c — Unit tests for the ConnectX-6 Dx interrupt module.
 *
 * Tests:
 *   1. cx6_isr function pointer is non-NULL (exists and is linkable).
 *   2. cx6_irq_work_handler function pointer is non-NULL.
 *   3. cx6_interrupt_init with NULL returns error.
 *   4. cx6_isr stub does not crash when called with NULL.
 *
 * Build:  gcc-13 -std=c11 -Wall -Wextra -Wpedantic
 */

#include "cx6_test_stubs.h"
#include "cx6_regs.h"
#include "cx6_priv.h"
#include "cx6_interrupt.h"

/* ------------------------------------------------------------------ */
/*  Test: cx6_isr function exists (linkable)                           */
/* ------------------------------------------------------------------ */

static void test_isr_exists(void)
{
    TEST_BEGIN("isr_exists");

    /* Taking the address proves the symbol links correctly */
    void (*fn_ptr)(const void *) = cx6_isr;
    TEST_ASSERT_TRUE(fn_ptr != NULL);

    TEST_END("isr_exists");
}

/* ------------------------------------------------------------------ */
/*  Test: cx6_irq_work_handler function exists (linkable)              */
/* ------------------------------------------------------------------ */

static void test_work_handler_exists(void)
{
    TEST_BEGIN("work_handler_exists");

    void (*fn_ptr)(struct k_work *) = cx6_irq_work_handler;
    TEST_ASSERT_TRUE(fn_ptr != NULL);

    TEST_END("work_handler_exists");
}

/* ------------------------------------------------------------------ */
/*  Test: cx6_interrupt_init with NULL returns error                    */
/* ------------------------------------------------------------------ */

static void test_interrupt_init_null(void)
{
    int32_t ret;

    TEST_BEGIN("interrupt_init_null");

    /*
     * The non-CONFIG_ETH_CX6_DX stub returns -ENOTSUP for any arg;
     * either -EINVAL or -ENOTSUP is an acceptable failure for NULL.
     */
    ret = cx6_interrupt_init(NULL);
    TEST_ASSERT_TRUE(ret != 0);

    TEST_END("interrupt_init_null");
}

/* ------------------------------------------------------------------ */
/*  Test: cx6_isr stub with NULL arg does not crash                    */
/* ------------------------------------------------------------------ */

static void test_isr_null_arg(void)
{
    TEST_BEGIN("isr_null_arg");

    /* Should be a no-op in the stub build — must not crash */
    cx6_isr(NULL);
    TEST_ASSERT_TRUE(1);  /* reached without crash */

    TEST_END("isr_null_arg");
}

/* ------------------------------------------------------------------ */
/*  Test: cx6_irq_work_handler stub with NULL does not crash           */
/* ------------------------------------------------------------------ */

static void test_work_handler_null(void)
{
    TEST_BEGIN("work_handler_null");

    cx6_irq_work_handler(NULL);
    TEST_ASSERT_TRUE(1);  /* reached without crash */

    TEST_END("work_handler_null");
}

/* ------------------------------------------------------------------ */
/*  Test: cx6_interrupt_deinit with NULL does not crash                 */
/* ------------------------------------------------------------------ */

static void test_interrupt_deinit_null(void)
{
    TEST_BEGIN("interrupt_deinit_null");

    cx6_interrupt_deinit(NULL);
    TEST_ASSERT_TRUE(1);  /* reached without crash */

    TEST_END("interrupt_deinit_null");
}

/* ================================================================== */
/*  Suite runner                                                      */
/* ================================================================== */

uint32_t run_interrupt_tests(void)
{
    uint32_t start_pass = g_test_pass_count;

    TEST_SUITE_BEGIN("cx6_interrupt");

    test_isr_exists();
    test_work_handler_exists();
    test_interrupt_init_null();
    test_isr_null_arg();
    test_work_handler_null();
    test_interrupt_deinit_null();

    TEST_SUITE_END("cx6_interrupt");

    return g_test_pass_count - start_pass;
}
