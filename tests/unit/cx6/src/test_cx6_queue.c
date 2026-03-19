/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * test_cx6_queue.c — Unit tests for the ConnectX-6 Dx queue module.
 *
 * Tests:
 *   1. WQE control segment construction and readback.
 *   2. WQE data segment construction and readback.
 *   3. CQE field parsing after injection.
 *   4. Ring-index wrapping (mask-based modulo).
 *   5. cx6_sq_post_tx with NULL device (error path).
 *   6. cx6_rq_post_buffers with NULL device (error path).
 *
 * Build:  gcc-13 -std=c11 -Wall -Wextra -Wpedantic
 */

#include "cx6_test_stubs.h"
#include "cx6_regs.h"
#include "cx6_cmd_if.h"
#include "cx6_desc.h"
#include "cx6_priv.h"
#include "cx6_queue.h"

/* ------------------------------------------------------------------ */
/*  Test: WQE control segment set / get                                */
/* ------------------------------------------------------------------ */

static void test_wqe_ctrl_set_get(void)
{
    uint8_t seg[16];

    TEST_BEGIN("wqe_ctrl_set_get");

    (void)memset(seg, 0, sizeof(seg));

    cx6_wqe_ctrl_set(seg,
                     CX6_WQE_OPCODE_SEND,  /* opcode */
                     0U,                    /* opmod */
                     42U,                   /* wqe_idx */
                     7U,                    /* qpn */
                     4U,                    /* ds_count */
                     CX6_CE_ALWAYS,         /* ce */
                     100U);                 /* general_id (TIS#) */

    TEST_ASSERT_EQUAL(CX6_WQE_OPCODE_SEND, cx6_wqe_ctrl_get_opcode(seg));
    TEST_ASSERT_EQUAL(42U, cx6_wqe_ctrl_get_wqe_idx(seg));
    TEST_ASSERT_EQUAL(7U,  cx6_wqe_ctrl_get_qpn(seg));

    TEST_END("wqe_ctrl_set_get");
}

/* ------------------------------------------------------------------ */
/*  Test: WQE data segment set / get                                   */
/* ------------------------------------------------------------------ */

static void test_wqe_data_set_get(void)
{
    uint8_t seg[16];

    TEST_BEGIN("wqe_data_set_get");

    (void)memset(seg, 0, sizeof(seg));

    cx6_wqe_data_set(seg,
                     1500U,                       /* byte_count */
                     UINT32_C(0x12345678),        /* lkey */
                     UINT64_C(0x00000000ABCD0000) /* addr */);

    TEST_ASSERT_EQUAL(1500U, cx6_wqe_data_get_byte_count(seg));
    TEST_ASSERT_EQUAL(UINT64_C(0x00000000ABCD0000),
                      cx6_wqe_data_get_addr(seg));

    TEST_END("wqe_data_set_get");
}

/* ------------------------------------------------------------------ */
/*  Test: CQE field parsing after injection                            */
/* ------------------------------------------------------------------ */

static void test_cqe_parsing(void)
{
    uint8_t cqe[64];

    TEST_BEGIN("cqe_parsing");

    cx6_test_inject_cqe(cqe,
                        CX6_CQE_OPC_REQ,   /* opcode */
                        5U,                 /* qpn */
                        12U,                /* wqe_counter */
                        256U,               /* byte_count */
                        1U);                /* owner */

    TEST_ASSERT_EQUAL(CX6_CQE_OPC_REQ, cx6_cqe_get_opcode(cqe));
    TEST_ASSERT_EQUAL(5U,   cx6_cqe_get_qpn(cqe));
    TEST_ASSERT_EQUAL(12U,  cx6_cqe_get_wqe_counter(cqe));
    TEST_ASSERT_EQUAL(256U, cx6_cqe_get_byte_count(cqe));
    TEST_ASSERT_EQUAL(1U,   cx6_cqe_get_owner(cqe));

    TEST_END("cqe_parsing");
}

/* ------------------------------------------------------------------ */
/*  Test: CQE owner bit 0 (SW-owned)                                   */
/* ------------------------------------------------------------------ */

static void test_cqe_owner_sw(void)
{
    uint8_t cqe[64];

    TEST_BEGIN("cqe_owner_sw");

    cx6_test_inject_cqe(cqe, CX6_CQE_OPC_RESP_SEND, 0U, 0U, 0U, 0U);
    TEST_ASSERT_EQUAL(0U, cx6_cqe_get_owner(cqe));

    TEST_END("cqe_owner_sw");
}

/* ------------------------------------------------------------------ */
/*  Test: Ring index wrapping via mask                                  */
/* ------------------------------------------------------------------ */

static void test_ring_index_wrapping(void)
{
    struct cx6_ring_meta meta;

    TEST_BEGIN("ring_index_wrapping");

    (void)memset(&meta, 0, sizeof(meta));
    meta.size  = 16U;
    meta.mask  = 15U;
    meta.prod  = 0U;
    meta.cons  = 0U;
    meta.phase = 1U;

    /* Advance producer to 17 — should wrap to index 1 */
    meta.prod = 17U;
    TEST_ASSERT_EQUAL(1U, meta.prod & meta.mask);

    /* Wrap at exact boundary */
    meta.prod = 16U;
    TEST_ASSERT_EQUAL(0U, meta.prod & meta.mask);

    /* Large value */
    meta.prod = 255U;
    TEST_ASSERT_EQUAL(15U, meta.prod & meta.mask);

    TEST_END("ring_index_wrapping");
}

/* ------------------------------------------------------------------ */
/*  Test: Ring full detection                                          */
/* ------------------------------------------------------------------ */

static void test_ring_full(void)
{
    struct cx6_ring_meta meta;

    TEST_BEGIN("ring_full");

    (void)memset(&meta, 0, sizeof(meta));
    meta.size  = 16U;
    meta.mask  = 15U;
    meta.cons  = 0U;

    /* Not full when prod - cons < size */
    meta.prod = 15U;
    TEST_ASSERT_TRUE((uint16_t)(meta.prod - meta.cons) < meta.size);

    /* Full when prod - cons == size */
    meta.prod = 16U;
    TEST_ASSERT_TRUE((uint16_t)(meta.prod - meta.cons) >= meta.size);

    TEST_END("ring_full");
}

/* ------------------------------------------------------------------ */
/*  Test: cx6_sq_post_tx with NULL dev returns -EINVAL                 */
/* ------------------------------------------------------------------ */

static void test_sq_post_tx_null(void)
{
    int32_t ret;
    uint8_t data[64];

    TEST_BEGIN("sq_post_tx_null");

    (void)memset(data, 0xAA, sizeof(data));

    ret = cx6_sq_post_tx(NULL, data, 64U);
    TEST_ASSERT_EQUAL(-EINVAL, ret);

    TEST_END("sq_post_tx_null");
}

/* ------------------------------------------------------------------ */
/*  Test: cx6_rq_post_buffers with NULL dev returns -EINVAL            */
/* ------------------------------------------------------------------ */

static void test_rq_post_buffers_null(void)
{
    int32_t ret;

    TEST_BEGIN("rq_post_buffers_null");

    ret = cx6_rq_post_buffers(NULL);
    TEST_ASSERT_EQUAL(-EINVAL, ret);

    TEST_END("rq_post_buffers_null");
}

/* ------------------------------------------------------------------ */
/*  Test: EQE injection and parsing                                    */
/* ------------------------------------------------------------------ */

static void test_eqe_parsing(void)
{
    uint8_t eqe[64];

    TEST_BEGIN("eqe_parsing");

    cx6_test_inject_eqe(eqe, CX6_EVENT_TYPE_COMP, 0U, 1U);

    TEST_ASSERT_EQUAL(CX6_EVENT_TYPE_COMP, cx6_eqe_get_event_type(eqe));
    TEST_ASSERT_EQUAL(0U,  cx6_eqe_get_sub_type(eqe));
    TEST_ASSERT_EQUAL(1U,  cx6_eqe_get_owner(eqe));

    TEST_END("eqe_parsing");
}

/* ------------------------------------------------------------------ */
/*  Test: WQE Ethernet segment helpers                                 */
/* ------------------------------------------------------------------ */

static void test_wqe_eth_segment(void)
{
    uint8_t seg[16];

    TEST_BEGIN("wqe_eth_segment");

    cx6_wqe_eth_clear(seg);

    cx6_wqe_eth_set_cs_flags(seg,
                             CX6_CS_FLAG_L3_CSUM | CX6_CS_FLAG_L4_CSUM);
    TEST_ASSERT_EQUAL(CX6_CS_FLAG_L3_CSUM | CX6_CS_FLAG_L4_CSUM,
                      seg[CX6_WQE_ETH_OFF_CS_FLAGS]);

    cx6_wqe_eth_set_inline_hdr(seg, 2U, 0x08, 0x00);
    TEST_ASSERT_EQUAL(0x08, seg[CX6_WQE_ETH_OFF_INLINE_HDR_START]);
    TEST_ASSERT_EQUAL(0x00, seg[CX6_WQE_ETH_OFF_INLINE_HDR_START + 1U]);

    TEST_END("wqe_eth_segment");
}

/* ================================================================== */
/*  Suite runner                                                      */
/* ================================================================== */

uint32_t run_queue_tests(void)
{
    uint32_t start_pass = g_test_pass_count;

    TEST_SUITE_BEGIN("cx6_queue");

    test_wqe_ctrl_set_get();
    test_wqe_data_set_get();
    test_cqe_parsing();
    test_cqe_owner_sw();
    test_ring_index_wrapping();
    test_ring_full();
    test_sq_post_tx_null();
    test_rq_post_buffers_null();
    test_eqe_parsing();
    test_wqe_eth_segment();

    TEST_SUITE_END("cx6_queue");

    return g_test_pass_count - start_pass;
}
