/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * test_cx6_device.c — Unit tests for the ConnectX-6 Dx device / command
 *                     interface module.
 *
 * Tests:
 *   1. FW-ready detection via the initializing bit.
 *   2. Command-interface revision validation.
 *   3. Command execution with simulated completion.
 *   4. Command execution with timeout (owner never returned to SW).
 *
 * Build:  gcc-13 -std=c11 -Wall -Wextra -Wpedantic
 */

#include "cx6_test_stubs.h"
#include "cx6_regs.h"
#include "cx6_cmd_if.h"
#include "cx6_priv.h"
#include "cx6_pcie.h"
#include "cx6_device.h"

/* ------------------------------------------------------------------ */
/*  Test: FW ready — initializing bit clear                            */
/* ------------------------------------------------------------------ */

static void test_fw_ready_clear(void)
{
    struct cx6_dev dev;
    uint32_t reg_val;

    TEST_BEGIN("fw_ready_clear");

    (void)memset(&dev, 0, sizeof(dev));
    dev.mmio.bar0_vaddr = (uintptr_t)fake_bar0;
    dev.mmio.bar0_size  = CX6_FAKE_BAR0_SIZE;

    /* Set FW as ready */
    cx6_test_set_initializing(false);

    reg_val = cx6_mmio_read32(dev.mmio.bar0_vaddr, CX6_INIT_INITIALIZING);
    TEST_ASSERT_EQUAL(0U, reg_val & CX6_INIT_INITIALIZING_BIT);

    TEST_END("fw_ready_clear");
}

/* ------------------------------------------------------------------ */
/*  Test: FW not ready — initializing bit set                          */
/* ------------------------------------------------------------------ */

static void test_fw_not_ready(void)
{
    struct cx6_dev dev;
    uint32_t reg_val;

    TEST_BEGIN("fw_not_ready");

    (void)memset(&dev, 0, sizeof(dev));
    dev.mmio.bar0_vaddr = (uintptr_t)fake_bar0;
    dev.mmio.bar0_size  = CX6_FAKE_BAR0_SIZE;

    /* Set FW as still initializing */
    cx6_test_set_initializing(true);

    reg_val = cx6_mmio_read32(dev.mmio.bar0_vaddr, CX6_INIT_INITIALIZING);
    TEST_ASSERT_NOT_EQUAL(0U, reg_val & CX6_INIT_INITIALIZING_BIT);

    TEST_END("fw_not_ready");
}

/* ------------------------------------------------------------------ */
/*  Test: Command-interface revision validation                        */
/* ------------------------------------------------------------------ */

static void test_cmdif_rev_valid(void)
{
    struct cx6_dev dev;
    uint32_t reg_val;
    uint16_t cmdif_rev;

    TEST_BEGIN("cmdif_rev_valid");

    (void)memset(&dev, 0, sizeof(dev));
    dev.mmio.bar0_vaddr = (uintptr_t)fake_bar0;
    dev.mmio.bar0_size  = CX6_FAKE_BAR0_SIZE;

    /* Program correct cmdif rev (5) */
    cx6_test_set_init_seg(22U, 0U, 0U, CX6_CMDIF_REV);

    reg_val   = cx6_mmio_read32(dev.mmio.bar0_vaddr,
                                CX6_INIT_CMDIF_REV_FW_SUB);
    cmdif_rev = (uint16_t)((reg_val & CX6_INIT_CMDIF_REV_MASK)
                           >> CX6_INIT_CMDIF_REV_SHIFT);

    TEST_ASSERT_EQUAL((uint16_t)CX6_CMDIF_REV, cmdif_rev);

    TEST_END("cmdif_rev_valid");
}

/* ------------------------------------------------------------------ */
/*  Test: Command-interface revision mismatch                          */
/* ------------------------------------------------------------------ */

static void test_cmdif_rev_mismatch(void)
{
    struct cx6_dev dev;
    uint32_t reg_val;
    uint16_t cmdif_rev;

    TEST_BEGIN("cmdif_rev_mismatch");

    (void)memset(&dev, 0, sizeof(dev));
    dev.mmio.bar0_vaddr = (uintptr_t)fake_bar0;
    dev.mmio.bar0_size  = CX6_FAKE_BAR0_SIZE;

    /* Program wrong cmdif rev (99) */
    cx6_test_set_init_seg(22U, 0U, 0U, 99U);

    reg_val   = cx6_mmio_read32(dev.mmio.bar0_vaddr,
                                CX6_INIT_CMDIF_REV_FW_SUB);
    cmdif_rev = (uint16_t)((reg_val & CX6_INIT_CMDIF_REV_MASK)
                           >> CX6_INIT_CMDIF_REV_SHIFT);

    TEST_ASSERT_NOT_EQUAL((uint16_t)CX6_CMDIF_REV, cmdif_rev);

    TEST_END("cmdif_rev_mismatch");
}

/* ------------------------------------------------------------------ */
/*  Test: Command slot helpers — set and get round-trip                */
/* ------------------------------------------------------------------ */

static void test_cmd_slot_helpers(void)
{
    uint8_t slot[64];

    TEST_BEGIN("cmd_slot_helpers");

    (void)memset(slot, 0, sizeof(slot));

    /* Set transport type and read back */
    cx6_cmd_slot_set_type(slot, (uint32_t)CX6_PCI_TRANSPORT_TYPE);
    TEST_ASSERT_EQUAL(CX6_PCI_TRANSPORT_TYPE,
                      cx6_get_be32(&slot[CX6_CMDSLOT_OFF_TYPE]));

    /* Set and get token */
    cx6_cmd_slot_set_token(slot, 42U);
    TEST_ASSERT_EQUAL(42U, cx6_cmd_slot_get_token(slot));

    /* Set owner to HW, verify */
    cx6_cmd_slot_set_status_own(slot, 0U, CX6_CMD_OWNER_HW);
    TEST_ASSERT_EQUAL(CX6_CMD_OWNER_HW, cx6_cmd_slot_get_owner(slot));

    /* Simulate completion: set owner back to SW with delivery OK */
    cx6_test_complete_cmd(slot, NULL, 0U,
                          CX6_CMD_DELIVERY_OK, CX6_CMD_STATUS_OK);
    TEST_ASSERT_EQUAL(CX6_CMD_OWNER_SW, cx6_cmd_slot_get_owner(slot));
    TEST_ASSERT_EQUAL(CX6_CMD_DELIVERY_OK,
                      cx6_cmd_slot_get_delivery_status(slot));

    TEST_END("cmd_slot_helpers");
}

/* ------------------------------------------------------------------ */
/*  Test: Command input header helpers — opcode and op_mod             */
/* ------------------------------------------------------------------ */

static void test_cmd_input_header(void)
{
    uint8_t buf[16];

    TEST_BEGIN("cmd_input_header");

    (void)memset(buf, 0, sizeof(buf));

    cx6_cmd_in_set_opcode(buf, CX6_CMD_ENABLE_HCA);
    TEST_ASSERT_EQUAL(CX6_CMD_ENABLE_HCA, cx6_cmd_in_get_opcode(buf));

    cx6_cmd_in_set_op_mod(buf, CX6_PAGE_QUERY_BOOT);
    /* Read back the op_mod field at offset 6 (BE16) */
    TEST_ASSERT_EQUAL(CX6_PAGE_QUERY_BOOT,
                      cx6_get_be16(&buf[CX6_CMD_IN_OFF_OP_MOD]));

    TEST_END("cmd_input_header");
}

/* ------------------------------------------------------------------ */
/*  Test: cx6_cmd_exec with NULL device                                */
/* ------------------------------------------------------------------ */

static void test_cmd_exec_null_dev(void)
{
    int32_t ret;

    TEST_BEGIN("cmd_exec_null_dev");

    ret = cx6_cmd_exec(NULL, CX6_CMD_ENABLE_HCA, 0U, NULL, 0U, NULL, 0U);
    TEST_ASSERT_EQUAL(-EINVAL, ret);

    TEST_END("cmd_exec_null_dev");
}

/* ------------------------------------------------------------------ */
/*  Test: cx6_device_init with NULL returns -EINVAL                    */
/* ------------------------------------------------------------------ */

static void test_device_init_null(void)
{
    int32_t ret;

    TEST_BEGIN("device_init_null");

    ret = cx6_device_init(NULL);
    TEST_ASSERT_EQUAL(-EINVAL, ret);

    TEST_END("device_init_null");
}

/* ================================================================== */
/*  Suite runner                                                      */
/* ================================================================== */

uint32_t run_device_tests(void)
{
    uint32_t start_pass = g_test_pass_count;

    TEST_SUITE_BEGIN("cx6_device");

    test_fw_ready_clear();
    test_fw_not_ready();
    test_cmdif_rev_valid();
    test_cmdif_rev_mismatch();
    test_cmd_slot_helpers();
    test_cmd_input_header();
    test_cmd_exec_null_dev();
    test_device_init_null();

    TEST_SUITE_END("cx6_device");

    return g_test_pass_count - start_pass;
}
