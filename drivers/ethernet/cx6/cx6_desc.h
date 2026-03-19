/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * cx6_desc.h — ConnectX-6 Dx queue descriptor formats: WQE segments,
 *              CQE fields, and EQE fields.
 *
 * Clean-room implementation derived from public hardware documentation.
 * NOT a Linux port — only hardware knowledge is used.
 *
 * MISRA C:2023 compliant: no bitfields for hardware access, fixed-width types,
 * no dynamic allocation, no recursion. All multi-byte hardware fields are
 * accessed through explicit big-endian helpers.
 */

#ifndef CX6_DESC_H
#define CX6_DESC_H

#include <stdint.h>
#include <stddef.h>
#include "cx6_cmd_if.h"  /* for cx6_put_be32, cx6_get_be32, etc. */

/* ========================================================================= */
/*  WQE Control Segment (16 bytes)                                           */
/* ========================================================================= */
/*
 * Byte layout:
 *   [0..3]   OPMOD_IDX_OPCODE (BE32): opmod[31:24], wqe_idx[23:8], opcode[7:0]
 *   [4..7]   QPN_DS (BE32):           qpn[31:8], ds_count[7:0]
 *   [8]      SIGNATURE
 *   [9..10]  Reserved
 *   [11]     FM_CE_SE:                fm[7:5], reserved[4], ce[3:2], se[1], reserved[0]
 *   [12..15] GENERAL_ID (BE32):       e.g. TIS number for Ethernet sends
 *
 * SAFETY RATIONALE: The control segment is the first 16 bytes of every WQE.
 * The NIC reads it to determine the operation type and queue association.
 * Incorrect encoding causes the NIC to execute the wrong operation or fault.
 */

#define CX6_WQE_CTRL_OFF_OPMOD_IDX_OPC  UINT32_C(0)
#define CX6_WQE_CTRL_OFF_QPN_DS         UINT32_C(4)
#define CX6_WQE_CTRL_OFF_SIGNATURE      UINT32_C(8)
#define CX6_WQE_CTRL_OFF_FM_CE_SE       UINT32_C(11)
#define CX6_WQE_CTRL_OFF_GENERAL_ID     UINT32_C(12)

/* Field shifts and masks within OPMOD_IDX_OPCODE (BE32 at offset 0) */
#define CX6_WQE_CTRL_OPMOD_SHIFT        UINT32_C(24)
#define CX6_WQE_CTRL_OPMOD_MASK         UINT32_C(0xFF000000)
#define CX6_WQE_CTRL_WQE_IDX_SHIFT      UINT32_C(8)
#define CX6_WQE_CTRL_WQE_IDX_MASK       UINT32_C(0x00FFFF00)
#define CX6_WQE_CTRL_OPCODE_MASK        UINT32_C(0x000000FF)

/* Field shifts and masks within QPN_DS (BE32 at offset 4) */
#define CX6_WQE_CTRL_QPN_SHIFT          UINT32_C(8)
#define CX6_WQE_CTRL_QPN_MASK           UINT32_C(0xFFFFFF00)
#define CX6_WQE_CTRL_DS_MASK            UINT32_C(0x000000FF)

/* Field shifts and masks within FM_CE_SE (byte at offset 11) */
#define CX6_WQE_CTRL_FM_SHIFT           UINT8_C(5)
#define CX6_WQE_CTRL_FM_MASK            UINT8_C(0xE0)
#define CX6_WQE_CTRL_CE_SHIFT           UINT8_C(2)
#define CX6_WQE_CTRL_CE_MASK            UINT8_C(0x0C)
#define CX6_WQE_CTRL_SE_BIT             UINT8_C(0x02)

/* ---- Control Segment Helpers ---- */

static inline void cx6_wqe_ctrl_set(uint8_t *seg,
                                    uint8_t opcode,
                                    uint8_t opmod,
                                    uint16_t wqe_idx,
                                    uint32_t qpn,
                                    uint8_t ds_count,
                                    uint8_t ce,
                                    uint32_t general_id)
{
    uint32_t w0 = ((uint32_t)opmod << CX6_WQE_CTRL_OPMOD_SHIFT) |
                  ((uint32_t)wqe_idx << CX6_WQE_CTRL_WQE_IDX_SHIFT) |
                  (uint32_t)opcode;
    uint32_t w1 = ((qpn << CX6_WQE_CTRL_QPN_SHIFT) & CX6_WQE_CTRL_QPN_MASK) |
                  ((uint32_t)ds_count & CX6_WQE_CTRL_DS_MASK);

    cx6_put_be32(&seg[CX6_WQE_CTRL_OFF_OPMOD_IDX_OPC], w0);
    cx6_put_be32(&seg[CX6_WQE_CTRL_OFF_QPN_DS], w1);
    seg[CX6_WQE_CTRL_OFF_SIGNATURE] = UINT8_C(0);
    seg[9]  = UINT8_C(0);
    seg[10] = UINT8_C(0);
    seg[CX6_WQE_CTRL_OFF_FM_CE_SE] =
        (uint8_t)((ce << CX6_WQE_CTRL_CE_SHIFT) & CX6_WQE_CTRL_CE_MASK);
    cx6_put_be32(&seg[CX6_WQE_CTRL_OFF_GENERAL_ID], general_id);
}

static inline uint8_t cx6_wqe_ctrl_get_opcode(const uint8_t *seg)
{
    uint32_t w0 = cx6_get_be32(&seg[CX6_WQE_CTRL_OFF_OPMOD_IDX_OPC]);
    return (uint8_t)(w0 & CX6_WQE_CTRL_OPCODE_MASK);
}

static inline uint16_t cx6_wqe_ctrl_get_wqe_idx(const uint8_t *seg)
{
    uint32_t w0 = cx6_get_be32(&seg[CX6_WQE_CTRL_OFF_OPMOD_IDX_OPC]);
    return (uint16_t)((w0 & CX6_WQE_CTRL_WQE_IDX_MASK) >> CX6_WQE_CTRL_WQE_IDX_SHIFT);
}

static inline uint32_t cx6_wqe_ctrl_get_qpn(const uint8_t *seg)
{
    uint32_t w1 = cx6_get_be32(&seg[CX6_WQE_CTRL_OFF_QPN_DS]);
    return (w1 & CX6_WQE_CTRL_QPN_MASK) >> CX6_WQE_CTRL_QPN_SHIFT;
}

/* ========================================================================= */
/*  WQE Ethernet Segment (16 bytes)                                          */
/* ========================================================================= */
/*
 * Byte layout:
 *   [0]      SWP_OUTER_L4_OFF
 *   [1]      SWP_OUTER_L3_OFF
 *   [2]      SWP_INNER_L4_OFF
 *   [3]      SWP_INNER_L3_OFF
 *   [4]      CS_FLAGS
 *   [5]      SWP_FLAGS
 *   [6..7]   MSS (BE16)
 *   [8..11]  FLOW_TABLE_META (BE32)
 *   [12..13] INLINE_HDR_SZ (BE16)
 *   [14..15] INLINE_HDR_START (first 2 bytes of inline Ethernet header)
 */

#define CX6_WQE_ETH_OFF_SWP_OUTER_L4   UINT32_C(0)
#define CX6_WQE_ETH_OFF_SWP_OUTER_L3   UINT32_C(1)
#define CX6_WQE_ETH_OFF_SWP_INNER_L4   UINT32_C(2)
#define CX6_WQE_ETH_OFF_SWP_INNER_L3   UINT32_C(3)
#define CX6_WQE_ETH_OFF_CS_FLAGS        UINT32_C(4)
#define CX6_WQE_ETH_OFF_SWP_FLAGS       UINT32_C(5)
#define CX6_WQE_ETH_OFF_MSS             UINT32_C(6)
#define CX6_WQE_ETH_OFF_FLOW_TABLE_META UINT32_C(8)
#define CX6_WQE_ETH_OFF_INLINE_HDR_SZ   UINT32_C(12)
#define CX6_WQE_ETH_OFF_INLINE_HDR_START UINT32_C(14)

/* ---- Ethernet Segment Helpers ---- */

static inline void cx6_wqe_eth_set_cs_flags(uint8_t *seg, uint8_t flags)
{
    seg[CX6_WQE_ETH_OFF_CS_FLAGS] = flags;
}

static inline void cx6_wqe_eth_set_mss(uint8_t *seg, uint16_t mss)
{
    cx6_put_be16(&seg[CX6_WQE_ETH_OFF_MSS], mss);
}

static inline void cx6_wqe_eth_set_inline_hdr(uint8_t *seg,
                                               uint16_t hdr_sz,
                                               uint8_t byte0,
                                               uint8_t byte1)
{
    cx6_put_be16(&seg[CX6_WQE_ETH_OFF_INLINE_HDR_SZ], hdr_sz);
    seg[CX6_WQE_ETH_OFF_INLINE_HDR_START]      = byte0;
    seg[CX6_WQE_ETH_OFF_INLINE_HDR_START + 1U] = byte1;
}

static inline void cx6_wqe_eth_clear(uint8_t *seg)
{
    uint32_t i;
    for (i = 0U; i < UINT32_C(16); i++) {
        seg[i] = UINT8_C(0);
    }
}

/* ========================================================================= */
/*  WQE Data Segment (16 bytes)                                              */
/* ========================================================================= */
/*
 * Byte layout:
 *   [0..3]   BYTE_COUNT (BE32)
 *   [4..7]   LKEY (BE32)
 *   [8..15]  ADDR (BE64)
 *
 * SAFETY RATIONALE: The data segment tells the NIC where to DMA packet
 * data from (TX) or to (RX). An incorrect address or length causes DMA
 * to/from wrong memory. The LKEY must match a registered memory region.
 */

#define CX6_WQE_DATA_OFF_BYTE_COUNT     UINT32_C(0)
#define CX6_WQE_DATA_OFF_LKEY           UINT32_C(4)
#define CX6_WQE_DATA_OFF_ADDR           UINT32_C(8)

static inline void cx6_wqe_data_set(uint8_t *seg,
                                    uint32_t byte_count,
                                    uint32_t lkey,
                                    uint64_t addr)
{
    cx6_put_be32(&seg[CX6_WQE_DATA_OFF_BYTE_COUNT], byte_count);
    cx6_put_be32(&seg[CX6_WQE_DATA_OFF_LKEY], lkey);
    cx6_put_be64(&seg[CX6_WQE_DATA_OFF_ADDR], addr);
}

static inline uint32_t cx6_wqe_data_get_byte_count(const uint8_t *seg)
{
    return cx6_get_be32(&seg[CX6_WQE_DATA_OFF_BYTE_COUNT]);
}

static inline uint64_t cx6_wqe_data_get_addr(const uint8_t *seg)
{
    return cx6_get_be64(&seg[CX6_WQE_DATA_OFF_ADDR]);
}

/* ========================================================================= */
/*  CQE — Completion Queue Entry (64 bytes)                                  */
/* ========================================================================= */
/*
 * Key field offsets:
 *   [44..47] BYTE_COUNT (BE32): number of bytes transferred
 *   [52..55] QPN word (BE32): QPN occupies bytes [53..55] (bits [23:0])
 *   [56..57] WQE_COUNTER (BE16)
 *   [60]     OPCODE: upper 4 bits = CQE opcode
 *   [63]     OWNER_FORMAT: owner[0], se[1], format[3:2]
 *
 * SAFETY RATIONALE: The CQE is written by the NIC to indicate completion.
 * The owner bit must be checked before reading other fields to avoid
 * processing stale or partially-written entries (torn reads).
 */

#define CX6_CQE_OFF_BYTE_COUNT          UINT32_C(44)
#define CX6_CQE_OFF_QPN_WORD            UINT32_C(52)
#define CX6_CQE_OFF_WQE_COUNTER         UINT32_C(56)
#define CX6_CQE_OFF_OPCODE              UINT32_C(60)
#define CX6_CQE_OFF_OWNER_FORMAT        UINT32_C(63)

/* CQE opcode values (upper 4 bits of byte at offset 60) */
#define CX6_CQE_OPC_RESP_SEND           UINT8_C(0x00)
#define CX6_CQE_OPC_REQ                 UINT8_C(0x01)
#define CX6_CQE_OPC_RESIZE_CQ           UINT8_C(0x02)
#define CX6_CQE_OPC_INVALID             UINT8_C(0x0F)

#define CX6_CQE_OPCODE_SHIFT            UINT8_C(4)
#define CX6_CQE_OPCODE_MASK             UINT8_C(0xF0)

/* Owner/format byte masks */
#define CX6_CQE_OWNER_BIT               UINT8_C(0x01)
#define CX6_CQE_SE_BIT                  UINT8_C(0x02)
#define CX6_CQE_FORMAT_MASK             UINT8_C(0x0C)
#define CX6_CQE_FORMAT_SHIFT            UINT8_C(2)

/* ---- CQE Helpers ---- */

static inline uint8_t cx6_cqe_get_owner(const uint8_t *cqe)
{
    return cqe[CX6_CQE_OFF_OWNER_FORMAT] & CX6_CQE_OWNER_BIT;
}

static inline uint8_t cx6_cqe_get_opcode(const uint8_t *cqe)
{
    return (uint8_t)((cqe[CX6_CQE_OFF_OPCODE] & CX6_CQE_OPCODE_MASK)
                     >> CX6_CQE_OPCODE_SHIFT);
}

static inline uint8_t cx6_cqe_get_format(const uint8_t *cqe)
{
    return (uint8_t)((cqe[CX6_CQE_OFF_OWNER_FORMAT] & CX6_CQE_FORMAT_MASK)
                     >> CX6_CQE_FORMAT_SHIFT);
}

static inline uint32_t cx6_cqe_get_byte_count(const uint8_t *cqe)
{
    return cx6_get_be32(&cqe[CX6_CQE_OFF_BYTE_COUNT]);
}

static inline uint32_t cx6_cqe_get_qpn(const uint8_t *cqe)
{
    uint32_t w = cx6_get_be32(&cqe[CX6_CQE_OFF_QPN_WORD]);
    return w & UINT32_C(0x00FFFFFF);
}

static inline uint16_t cx6_cqe_get_wqe_counter(const uint8_t *cqe)
{
    return cx6_get_be16(&cqe[CX6_CQE_OFF_WQE_COUNTER]);
}

static inline uint8_t cx6_cqe_get_se(const uint8_t *cqe)
{
    return (cqe[CX6_CQE_OFF_OWNER_FORMAT] & CX6_CQE_SE_BIT) != 0U
           ? UINT8_C(1) : UINT8_C(0);
}

/* ========================================================================= */
/*  EQE — Event Queue Entry (64 bytes)                                       */
/* ========================================================================= */
/*
 * Key field offsets:
 *   [1]      SUB_TYPE
 *   [56]     EVENT_TYPE
 *   [63]     OWNER: owner[0]
 */

#define CX6_EQE_OFF_SUB_TYPE            UINT32_C(1)
#define CX6_EQE_OFF_EVENT_TYPE          UINT32_C(56)
#define CX6_EQE_OFF_OWNER               UINT32_C(63)

/* Event types */
#define CX6_EVENT_TYPE_COMP             UINT8_C(0x00)
#define CX6_EVENT_TYPE_CQ_ERROR         UINT8_C(0x04)
#define CX6_EVENT_TYPE_CMD_COMPLETION   UINT8_C(0x0A)
#define CX6_EVENT_TYPE_PAGE_REQUEST     UINT8_C(0x0B)

/* Owner bit */
#define CX6_EQE_OWNER_BIT              UINT8_C(0x01)

/* ---- EQE Helpers ---- */

static inline uint8_t cx6_eqe_get_owner(const uint8_t *eqe)
{
    return eqe[CX6_EQE_OFF_OWNER] & CX6_EQE_OWNER_BIT;
}

static inline uint8_t cx6_eqe_get_event_type(const uint8_t *eqe)
{
    return eqe[CX6_EQE_OFF_EVENT_TYPE];
}

static inline uint8_t cx6_eqe_get_sub_type(const uint8_t *eqe)
{
    return eqe[CX6_EQE_OFF_SUB_TYPE];
}

#endif /* CX6_DESC_H */
