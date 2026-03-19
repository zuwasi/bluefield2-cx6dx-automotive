/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * test_cx6_pcie.c — Unit tests for the ConnectX-6 Dx PCIe module.
 *
 * Tests:
 *   1. cx6_pcie_init with NULL device pointer (expect -EINVAL / -ENOTSUP).
 *   2. BAR0 mapping verification with the fake MMIO region.
 *
 * Build:  gcc-13 -std=c11 -Wall -Wextra -Wpedantic
 */

#include "cx6_test_stubs.h"
#include "cx6_regs.h"
#include "cx6_priv.h"
#include "cx6_pcie.h"

/* ------------------------------------------------------------------ */
/*  Test: cx6_pcie_init with NULL pointer                              */
/* ------------------------------------------------------------------ */

static void test_pcie_init_null(void)
{
    int32_t ret;

    TEST_BEGIN("pcie_init_null");

    /*
     * The non-CONFIG_PCIE stub returns -ENOTSUP for any argument.
     * Both -EINVAL and -ENOTSUP are acceptable failure codes for NULL.
     */
    ret = cx6_pcie_init(NULL);
    TEST_ASSERT_TRUE(ret != 0);

    TEST_END("pcie_init_null");
}

/* ------------------------------------------------------------------ */
/*  Test: BAR0 mapping with fake MMIO region                           */
/* ------------------------------------------------------------------ */

static void test_pcie_bar0_fake_mmio(void)
{
    struct cx6_dev dev;
    uint32_t reg_val;

    TEST_BEGIN("pcie_bar0_fake_mmio");

    (void)memset(&dev, 0, sizeof(dev));

    /*
     * Manually set the MMIO fields to point at our fake BAR0 region,
     * simulating what cx6_pcie_map_bars would do on real hardware.
     */
    dev.mmio.bar0_vaddr = (uintptr_t)fake_bar0;
    dev.mmio.bar0_size  = CX6_FAKE_BAR0_SIZE;

    /* Program init segment with known values */
    cx6_test_set_init_seg(22U, 33U, 44U, CX6_CMDIF_REV);
    cx6_test_set_initializing(false);

    /* Read back the FW revision register via MMIO helper */
    reg_val = cx6_mmio_read32(dev.mmio.bar0_vaddr, CX6_INIT_FW_REV);

    /* Verify major = 22, minor = 33 */
    TEST_ASSERT_EQUAL(22U, (reg_val & CX6_INIT_FW_REV_MAJOR_MASK)
                             >> CX6_INIT_FW_REV_MAJOR_SHIFT);
    TEST_ASSERT_EQUAL(33U, reg_val & CX6_INIT_FW_REV_MINOR_MASK);

    /* Read the initializing register — should be 0 (ready) */
    reg_val = cx6_mmio_read32(dev.mmio.bar0_vaddr, CX6_INIT_INITIALIZING);
    TEST_ASSERT_EQUAL(0U, reg_val & CX6_INIT_INITIALIZING_BIT);

    /* Verify BAR0 size is at least 8 KiB */
    TEST_ASSERT_TRUE(dev.mmio.bar0_size >= UINT32_C(0x2000));

    TEST_END("pcie_bar0_fake_mmio");
}

/* ------------------------------------------------------------------ */
/*  Test: BAR0 mapping with NULL device returns error                  */
/* ------------------------------------------------------------------ */

static void test_pcie_map_bars_null(void)
{
    int32_t ret;

    TEST_BEGIN("pcie_map_bars_null");

    ret = cx6_pcie_map_bars(NULL);
    TEST_ASSERT_TRUE(ret != 0);

    TEST_END("pcie_map_bars_null");
}

/* ------------------------------------------------------------------ */
/*  Test: MMIO write / read round-trip on fake BAR0                    */
/* ------------------------------------------------------------------ */

static void test_pcie_mmio_roundtrip(void)
{
    uintptr_t base;
    uint32_t  val;

    TEST_BEGIN("pcie_mmio_roundtrip");

    base = (uintptr_t)fake_bar0;

    cx6_mmio_write32(base, UINT32_C(0x100), UINT32_C(0xDEADBEEF));
    val = cx6_mmio_read32(base, UINT32_C(0x100));

    TEST_ASSERT_EQUAL(UINT32_C(0xDEADBEEF), val);

    TEST_END("pcie_mmio_roundtrip");
}

/* ================================================================== */
/*  Suite runner                                                      */
/* ================================================================== */

uint32_t run_pcie_tests(void)
{
    uint32_t start_pass = g_test_pass_count;

    TEST_SUITE_BEGIN("cx6_pcie");

    test_pcie_init_null();
    test_pcie_bar0_fake_mmio();
    test_pcie_map_bars_null();
    test_pcie_mmio_roundtrip();

    TEST_SUITE_END("cx6_pcie");

    return g_test_pass_count - start_pass;
}
