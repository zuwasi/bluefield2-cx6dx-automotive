/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * cx6_test_stubs.c — Implementation of the host-based unit-test harness
 *                    for the ConnectX-6 Dx Zephyr RTOS Ethernet driver.
 *
 * All fake MMIO values are stored big-endian to match hardware register
 * semantics.  The init-segment helpers use cx6_put_be32 / cx6_put_be16
 * from the real driver headers.
 *
 * Build:  gcc-13 -std=c11 -Wall -Wextra -Wpedantic
 */

#include "cx6_test_stubs.h"

/*
 * Include real driver headers so we can use the exact register offsets,
 * BE accessors, and descriptor helpers the production code uses.
 */
#include "cx6_regs.h"
#include "cx6_cmd_if.h"
#include "cx6_desc.h"

/* ================================================================== */
/*  Fake BAR0 storage                                                 */
/* ================================================================== */

uint8_t fake_bar0[CX6_FAKE_BAR0_SIZE];

/* ================================================================== */
/*  Test counters                                                     */
/* ================================================================== */

uint32_t g_test_pass_count = 0U;
uint32_t g_test_fail_count = 0U;

/* ================================================================== */
/*  cx6_test_reset_all                                                */
/* ================================================================== */

void cx6_test_reset_all(void)
{
    (void)memset(fake_bar0, 0, sizeof(fake_bar0));
}

/* ================================================================== */
/*  cx6_test_set_init_seg                                             */
/* ================================================================== */

void cx6_test_set_init_seg(uint16_t fw_major, uint16_t fw_minor,
                           uint16_t fw_sub,   uint16_t cmdif_rev)
{
    /*
     * Register at CX6_INIT_FW_REV (0x000):
     *   [31:16] = fw_major, [15:0] = fw_minor
     *
     * Register at CX6_INIT_CMDIF_REV_FW_SUB (0x004):
     *   [31:16] = cmdif_rev, [15:0] = fw_sub
     *
     * The MMIO model stores the 32-bit value exactly as the NIC would
     * present it — big-endian on the wire.  cx6_mmio_read32 on the host
     * test path reads a native uint32_t, so we store the value in host
     * byte order (the host test build of cx6_mmio_read32 does a plain
     * dereference, not a byte-swap).
     */
    uint32_t fw_rev_val  = ((uint32_t)fw_major << 16U) | (uint32_t)fw_minor;
    uint32_t cmdif_val   = ((uint32_t)cmdif_rev << 16U) | (uint32_t)fw_sub;

    /* Write as native uint32_t — matches cx6_mmio_read32 host semantics */
    uint32_t *fw_rev_ptr  = (uint32_t *)(void *)&fake_bar0[CX6_INIT_FW_REV];
    uint32_t *cmdif_ptr   = (uint32_t *)(void *)&fake_bar0[CX6_INIT_CMDIF_REV_FW_SUB];

    *fw_rev_ptr = fw_rev_val;
    *cmdif_ptr  = cmdif_val;
}

/* ================================================================== */
/*  cx6_test_set_initializing                                         */
/* ================================================================== */

void cx6_test_set_initializing(bool initializing)
{
    uint32_t *reg = (uint32_t *)(void *)&fake_bar0[CX6_INIT_INITIALIZING];

    if (initializing) {
        *reg = CX6_INIT_INITIALIZING_BIT;
    } else {
        *reg = 0U;
    }
}

/* ================================================================== */
/*  cx6_test_complete_cmd                                             */
/* ================================================================== */

void cx6_test_complete_cmd(uint8_t *slot_ptr,
                           const void *out_data, size_t out_data_len,
                           uint8_t delivery_status, uint8_t cmd_status)
{
    if (slot_ptr == NULL) {
        return;
    }

    /* Write output inline data at offset 32..47 */
    if ((out_data != NULL) && (out_data_len > 0U)) {
        size_t copy_len = out_data_len;
        if (copy_len > 16U) {
            copy_len = 16U;
        }
        (void)memcpy(&slot_ptr[CX6_CMDSLOT_OFF_OUT_DATA], out_data, copy_len);
    }

    /* Set delivery status and hand ownership back to SW */
    cx6_cmd_slot_set_status_own(slot_ptr, delivery_status, CX6_CMD_OWNER_SW);

    /* If delivery is OK, also write the cmd_status in the output data */
    if (delivery_status == CX6_CMD_DELIVERY_OK) {
        slot_ptr[CX6_CMDSLOT_OFF_OUT_DATA + CX6_CMD_OUT_OFF_STATUS] =
            cmd_status;
    }
}

/* ================================================================== */
/*  cx6_test_inject_cqe                                               */
/* ================================================================== */

void cx6_test_inject_cqe(uint8_t *cqe_buf, uint8_t opcode, uint32_t qpn,
                         uint16_t wqe_counter, uint32_t byte_count,
                         uint8_t owner)
{
    if (cqe_buf == NULL) {
        return;
    }

    (void)memset(cqe_buf, 0, CX6_CQE_SIZE);

    /* Byte count at offset 44 (BE32) */
    cx6_put_be32(&cqe_buf[CX6_CQE_OFF_BYTE_COUNT], byte_count);

    /* QPN word at offset 52 (BE32), QPN in lower 24 bits */
    cx6_put_be32(&cqe_buf[CX6_CQE_OFF_QPN_WORD], qpn & UINT32_C(0x00FFFFFF));

    /* WQE counter at offset 56 (BE16) */
    cx6_put_be16(&cqe_buf[CX6_CQE_OFF_WQE_COUNTER], wqe_counter);

    /* Opcode at offset 60 — upper nibble */
    cqe_buf[CX6_CQE_OFF_OPCODE] =
        (uint8_t)((opcode << CX6_CQE_OPCODE_SHIFT) & CX6_CQE_OPCODE_MASK);

    /* Owner/format byte at offset 63 — owner in bit 0 */
    cqe_buf[CX6_CQE_OFF_OWNER_FORMAT] = (owner & CX6_CQE_OWNER_BIT);
}

/* ================================================================== */
/*  cx6_test_inject_eqe                                               */
/* ================================================================== */

void cx6_test_inject_eqe(uint8_t *eqe_buf, uint8_t event_type,
                         uint8_t sub_type, uint8_t owner)
{
    if (eqe_buf == NULL) {
        return;
    }

    (void)memset(eqe_buf, 0, CX6_EQE_SIZE);

    eqe_buf[CX6_EQE_OFF_SUB_TYPE]   = sub_type;
    eqe_buf[CX6_EQE_OFF_EVENT_TYPE] = event_type;
    eqe_buf[CX6_EQE_OFF_OWNER]      = (owner & CX6_EQE_OWNER_BIT);
}
