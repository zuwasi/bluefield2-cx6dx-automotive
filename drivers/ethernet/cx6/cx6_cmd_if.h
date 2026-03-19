/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * cx6_cmd_if.h — ConnectX-6 Dx command interface opcodes, mailbox layout,
 *                and byte-level accessor helpers.
 *
 * Clean-room implementation derived from public hardware documentation.
 * NOT a Linux port — only hardware knowledge is used.
 *
 * MISRA C:2023 compliant: no bitfields for hardware access, fixed-width types,
 * no dynamic allocation, no recursion. All multi-byte hardware fields are
 * accessed through explicit big-endian helpers using byte-level stores.
 */

#ifndef CX6_CMD_IF_H
#define CX6_CMD_IF_H

#include <stdint.h>
#include <stddef.h>
#include <string.h>

/* ========================================================================= */
/*  Big-Endian Byte-Level Accessors                                          */
/* ========================================================================= */
/*
 * SAFETY RATIONALE: Hardware registers and descriptors are big-endian.
 * These helpers perform byte-level access to avoid alignment and endianness
 * issues on any host CPU. No bitfield structs are used (MISRA C:2023 Dir 4.6,
 * Rule 6.1 advisory).
 */

static inline void cx6_put_be16(uint8_t *buf, uint16_t val)
{
    buf[0] = (uint8_t)(val >> 8U);
    buf[1] = (uint8_t)(val & UINT16_C(0xFF));
}

static inline uint16_t cx6_get_be16(const uint8_t *buf)
{
    return (uint16_t)(((uint16_t)buf[0] << 8U) | (uint16_t)buf[1]);
}

static inline void cx6_put_be32(uint8_t *buf, uint32_t val)
{
    buf[0] = (uint8_t)(val >> 24U);
    buf[1] = (uint8_t)((val >> 16U) & UINT32_C(0xFF));
    buf[2] = (uint8_t)((val >> 8U) & UINT32_C(0xFF));
    buf[3] = (uint8_t)(val & UINT32_C(0xFF));
}

static inline uint32_t cx6_get_be32(const uint8_t *buf)
{
    return ((uint32_t)buf[0] << 24U) |
           ((uint32_t)buf[1] << 16U) |
           ((uint32_t)buf[2] << 8U)  |
           (uint32_t)buf[3];
}

static inline void cx6_put_be64(uint8_t *buf, uint64_t val)
{
    cx6_put_be32(&buf[0], (uint32_t)(val >> 32U));
    cx6_put_be32(&buf[4], (uint32_t)(val & UINT64_C(0xFFFFFFFF)));
}

static inline uint64_t cx6_get_be64(const uint8_t *buf)
{
    return ((uint64_t)cx6_get_be32(&buf[0]) << 32U) |
           (uint64_t)cx6_get_be32(&buf[4]);
}

/* ========================================================================= */
/*  Command Opcodes (firmware command interface)                             */
/* ========================================================================= */

/* HCA lifecycle */
#define CX6_CMD_ENABLE_HCA              UINT16_C(0x0104)
#define CX6_CMD_DISABLE_HCA             UINT16_C(0x0105)
#define CX6_CMD_QUERY_HCA_CAP           UINT16_C(0x0100)
#define CX6_CMD_SET_HCA_CAP             UINT16_C(0x0109)
#define CX6_CMD_INIT_HCA                UINT16_C(0x0102)
#define CX6_CMD_TEARDOWN_HCA            UINT16_C(0x0103)

/* Page management */
#define CX6_CMD_QUERY_PAGES             UINT16_C(0x0107)
#define CX6_CMD_MANAGE_PAGES            UINT16_C(0x0108)

/* ISSI (Initial Software Stack Interface) */
#define CX6_CMD_QUERY_ISSI              UINT16_C(0x010A)
#define CX6_CMD_SET_ISSI                UINT16_C(0x010B)

/* Driver version */
#define CX6_CMD_SET_DRIVER_VERSION      UINT16_C(0x010D)

/* Memory key */
#define CX6_CMD_CREATE_MKEY             UINT16_C(0x0200)
#define CX6_CMD_DESTROY_MKEY            UINT16_C(0x0202)

/* Event queue */
#define CX6_CMD_CREATE_EQ               UINT16_C(0x0301)
#define CX6_CMD_DESTROY_EQ              UINT16_C(0x0302)

/* Completion queue */
#define CX6_CMD_CREATE_CQ               UINT16_C(0x0400)
#define CX6_CMD_DESTROY_CQ              UINT16_C(0x0401)
#define CX6_CMD_MODIFY_CQ               UINT16_C(0x0403)

/* Queue pair */
#define CX6_CMD_CREATE_QP               UINT16_C(0x0500)
#define CX6_CMD_DESTROY_QP              UINT16_C(0x0501)

/* Resource allocation */
#define CX6_CMD_ALLOC_PD                UINT16_C(0x0800)
#define CX6_CMD_DEALLOC_PD              UINT16_C(0x0801)
#define CX6_CMD_ALLOC_UAR               UINT16_C(0x0802)
#define CX6_CMD_DEALLOC_UAR             UINT16_C(0x0803)
#define CX6_CMD_ACCESS_REG              UINT16_C(0x0805)
#define CX6_CMD_ALLOC_TRANSPORT_DOMAIN  UINT16_C(0x0816)

/* Steering / NIC objects */
#define CX6_CMD_CREATE_TIR              UINT16_C(0x0900)
#define CX6_CMD_CREATE_SQ               UINT16_C(0x0904)
#define CX6_CMD_MODIFY_SQ               UINT16_C(0x0905)
#define CX6_CMD_DESTROY_SQ              UINT16_C(0x0906)
#define CX6_CMD_CREATE_RQ               UINT16_C(0x0908)
#define CX6_CMD_MODIFY_RQ               UINT16_C(0x0909)
#define CX6_CMD_DESTROY_RQ              UINT16_C(0x090A)
#define CX6_CMD_CREATE_TIS              UINT16_C(0x0912)

/* NIC vport */
#define CX6_CMD_QUERY_NIC_VPORT_CONTEXT UINT16_C(0x0754)
#define CX6_CMD_MODIFY_NIC_VPORT_CONTEXT UINT16_C(0x0755)

/* ========================================================================= */
/*  Command Slot Layout — Field Offsets within a 64-byte slot                */
/* ========================================================================= */
/*
 * SAFETY RATIONALE: The command slot is a 64-byte DMA-coherent structure
 * shared between the driver (software) and the NIC firmware (hardware).
 * Field placement is dictated by the hardware spec and must never change.
 * All multi-byte fields are big-endian.
 */

#define CX6_CMDSLOT_OFF_TYPE            UINT32_C(0)   /* 4 bytes: transport type */
#define CX6_CMDSLOT_OFF_INLEN           UINT32_C(4)   /* 4 bytes: input length */
#define CX6_CMDSLOT_OFF_IN_PTR          UINT32_C(8)   /* 8 bytes: input mailbox DMA ptr */
#define CX6_CMDSLOT_OFF_IN_DATA         UINT32_C(16)  /* 16 bytes: inline input data */
#define CX6_CMDSLOT_OFF_OUT_DATA        UINT32_C(32)  /* 16 bytes: inline output data */
#define CX6_CMDSLOT_OFF_OUT_PTR         UINT32_C(48)  /* 8 bytes: output mailbox DMA ptr */
#define CX6_CMDSLOT_OFF_OUTLEN          UINT32_C(56)  /* 4 bytes: output length */
#define CX6_CMDSLOT_OFF_TOKEN           UINT32_C(60)  /* 1 byte: command token */
#define CX6_CMDSLOT_OFF_SIG             UINT32_C(61)  /* 1 byte: signature */
#define CX6_CMDSLOT_OFF_STATUS_OWN      UINT32_C(63)  /* 1 byte: status[7:1], owner[0] */

/* ========================================================================= */
/*  Mailbox Block Layout — Field Offsets within a 576-byte block             */
/* ========================================================================= */
/*
 * Each mailbox block carries 512 bytes of data payload followed by a
 * 64-byte control trailer used for chaining and integrity.
 */

#define CX6_MBOX_OFF_DATA               UINT32_C(0)     /* 512 bytes: data payload */
#define CX6_MBOX_OFF_NEXT_PTR           UINT32_C(560)   /* 8 bytes: next block DMA ptr */
#define CX6_MBOX_OFF_BLOCK_NUM          UINT32_C(568)   /* 4 bytes: block number */
#define CX6_MBOX_OFF_TOKEN              UINT32_C(573)   /* 1 byte: token (must match slot) */
#define CX6_MBOX_OFF_CTRL_SIG           UINT32_C(574)   /* 1 byte: control signature */
#define CX6_MBOX_OFF_SIG                UINT32_C(575)   /* 1 byte: block signature */

/* ========================================================================= */
/*  Command Input Header — Field Offsets (within input data/mailbox)         */
/* ========================================================================= */

#define CX6_CMD_IN_OFF_OPCODE           UINT32_C(0)   /* 2 bytes: opcode (BE16) */
#define CX6_CMD_IN_OFF_UID              UINT32_C(2)   /* 2 bytes: UID (BE16) */
#define CX6_CMD_IN_OFF_OP_MOD           UINT32_C(6)   /* 2 bytes: op modifier (BE16) */

/* ========================================================================= */
/*  Command Output Header — Field Offsets (within output data/mailbox)       */
/* ========================================================================= */

#define CX6_CMD_OUT_OFF_STATUS          UINT32_C(0)   /* 1 byte: status code */
#define CX6_CMD_OUT_OFF_SYNDROME        UINT32_C(4)   /* 4 bytes: syndrome (BE32) */

/* ========================================================================= */
/*  Page Query / Manage op_mod Values                                        */
/* ========================================================================= */

#define CX6_PAGE_QUERY_BOOT             UINT16_C(1)
#define CX6_PAGE_QUERY_INIT             UINT16_C(2)
#define CX6_PAGE_MANAGE_GIVE            UINT16_C(0)
#define CX6_PAGE_MANAGE_RECLAIM         UINT16_C(1)

/* ========================================================================= */
/*  Command Slot Inline Helpers                                              */
/* ========================================================================= */
/*
 * SAFETY RATIONALE: These helpers enforce correct byte ordering and field
 * placement for the DMA-shared command slot. Using raw pointer arithmetic
 * on the byte array ensures no compiler-inserted padding can corrupt the
 * hardware layout.
 */

static inline void cx6_cmd_slot_set_type(uint8_t *slot, uint32_t type)
{
    cx6_put_be32(&slot[CX6_CMDSLOT_OFF_TYPE], type);
}

static inline void cx6_cmd_slot_set_inlen(uint8_t *slot, uint32_t inlen)
{
    cx6_put_be32(&slot[CX6_CMDSLOT_OFF_INLEN], inlen);
}

static inline void cx6_cmd_slot_set_in_ptr(uint8_t *slot, uint64_t addr)
{
    cx6_put_be64(&slot[CX6_CMDSLOT_OFF_IN_PTR], addr);
}

static inline void cx6_cmd_slot_set_in_data(uint8_t *slot,
                                            const uint8_t *data,
                                            uint32_t len)
{
    if (len > UINT32_C(16)) {
        len = UINT32_C(16);
    }
    (void)memcpy(&slot[CX6_CMDSLOT_OFF_IN_DATA], data, (size_t)len);
}

static inline void cx6_cmd_slot_get_out_data(const uint8_t *slot,
                                             uint8_t *data,
                                             uint32_t len)
{
    if (len > UINT32_C(16)) {
        len = UINT32_C(16);
    }
    (void)memcpy(data, &slot[CX6_CMDSLOT_OFF_OUT_DATA], (size_t)len);
}

static inline void cx6_cmd_slot_set_out_ptr(uint8_t *slot, uint64_t addr)
{
    cx6_put_be64(&slot[CX6_CMDSLOT_OFF_OUT_PTR], addr);
}

static inline void cx6_cmd_slot_set_outlen(uint8_t *slot, uint32_t outlen)
{
    cx6_put_be32(&slot[CX6_CMDSLOT_OFF_OUTLEN], outlen);
}

static inline void cx6_cmd_slot_set_token(uint8_t *slot, uint8_t token)
{
    slot[CX6_CMDSLOT_OFF_TOKEN] = token;
}

static inline uint8_t cx6_cmd_slot_get_token(const uint8_t *slot)
{
    return slot[CX6_CMDSLOT_OFF_TOKEN];
}

static inline void cx6_cmd_slot_set_sig(uint8_t *slot, uint8_t sig)
{
    slot[CX6_CMDSLOT_OFF_SIG] = sig;
}

/**
 * Set the status_own byte: status[7:1] | owner[0].
 */
static inline void cx6_cmd_slot_set_status_own(uint8_t *slot,
                                               uint8_t status,
                                               uint8_t owner)
{
    slot[CX6_CMDSLOT_OFF_STATUS_OWN] =
        (uint8_t)((uint8_t)(status << 1U) | (owner & UINT8_C(0x01)));
}

/**
 * Get the status_own byte and extract status and owner.
 */
static inline uint8_t cx6_cmd_slot_get_status_own(const uint8_t *slot)
{
    return slot[CX6_CMDSLOT_OFF_STATUS_OWN];
}

static inline uint8_t cx6_cmd_slot_get_owner(const uint8_t *slot)
{
    return slot[CX6_CMDSLOT_OFF_STATUS_OWN] & UINT8_C(0x01);
}

static inline uint8_t cx6_cmd_slot_get_status(const uint8_t *slot)
{
    return (uint8_t)(slot[CX6_CMDSLOT_OFF_STATUS_OWN] >> 1U);
}

/**
 * Get the delivery status from status[7:1] field.
 * Delivery status occupies the upper portion of the status field.
 */
static inline uint8_t cx6_cmd_slot_get_delivery_status(const uint8_t *slot)
{
    return (uint8_t)(slot[CX6_CMDSLOT_OFF_STATUS_OWN] >> 1U);
}

/* ========================================================================= */
/*  Mailbox Block Helpers                                                    */
/* ========================================================================= */

static inline void cx6_mbox_set_next_ptr(uint8_t *block, uint64_t addr)
{
    cx6_put_be64(&block[CX6_MBOX_OFF_NEXT_PTR], addr);
}

static inline void cx6_mbox_set_block_num(uint8_t *block, uint32_t num)
{
    cx6_put_be32(&block[CX6_MBOX_OFF_BLOCK_NUM], num);
}

static inline void cx6_mbox_set_token(uint8_t *block, uint8_t token)
{
    block[CX6_MBOX_OFF_TOKEN] = token;
}

static inline void cx6_mbox_set_ctrl_sig(uint8_t *block, uint8_t sig)
{
    block[CX6_MBOX_OFF_CTRL_SIG] = sig;
}

static inline void cx6_mbox_set_sig(uint8_t *block, uint8_t sig)
{
    block[CX6_MBOX_OFF_SIG] = sig;
}

/* ========================================================================= */
/*  Command Input/Output Header Helpers                                      */
/* ========================================================================= */

static inline void cx6_cmd_in_set_opcode(uint8_t *buf, uint16_t opcode)
{
    cx6_put_be16(&buf[CX6_CMD_IN_OFF_OPCODE], opcode);
}

static inline uint16_t cx6_cmd_in_get_opcode(const uint8_t *buf)
{
    return cx6_get_be16(&buf[CX6_CMD_IN_OFF_OPCODE]);
}

static inline void cx6_cmd_in_set_uid(uint8_t *buf, uint16_t uid)
{
    cx6_put_be16(&buf[CX6_CMD_IN_OFF_UID], uid);
}

static inline void cx6_cmd_in_set_op_mod(uint8_t *buf, uint16_t op_mod)
{
    cx6_put_be16(&buf[CX6_CMD_IN_OFF_OP_MOD], op_mod);
}

static inline uint8_t cx6_cmd_out_get_status(const uint8_t *buf)
{
    return buf[CX6_CMD_OUT_OFF_STATUS];
}

static inline uint32_t cx6_cmd_out_get_syndrome(const uint8_t *buf)
{
    return cx6_get_be32(&buf[CX6_CMD_OUT_OFF_SYNDROME]);
}

#endif /* CX6_CMD_IF_H */
