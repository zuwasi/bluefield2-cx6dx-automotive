/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * cx6_regs.h — ConnectX-6 Dx hardware register offsets, masks, and constants.
 *
 * Clean-room implementation derived from public hardware documentation.
 * NOT a Linux port — only hardware knowledge is used.
 *
 * MISRA C:2023 compliant: no bitfields for hardware access, fixed-width types,
 * no dynamic allocation, no recursion.
 */

#ifndef CX6_REGS_H
#define CX6_REGS_H

#include <stdint.h>

/* ========================================================================= */
/*  PCI Device Identification                                                */
/* ========================================================================= */

#define CX6_PCI_VENDOR_ID               UINT16_C(0x15B3)
#define CX6_PCI_DEVICE_ID_PF            UINT16_C(0x101D)
#define CX6_PCI_DEVICE_ID_VF            UINT16_C(0x101E)

/* ========================================================================= */
/*  BAR0 — Initialization Segment Layout                                     */
/* ========================================================================= */
/*
 * SAFETY RATIONALE: These offsets define the memory-mapped register layout
 * of the ConnectX-6 Dx initialization segment at the base of BAR0. All
 * accesses must use volatile MMIO helpers and must never use bitfield
 * structs (MISRA C:2023 Rule 6.1 advisory for hardware portability).
 */

/** Firmware revision register: major[31:16], minor[15:0] */
#define CX6_INIT_FW_REV                 UINT32_C(0x000)
#define CX6_INIT_FW_REV_MAJOR_SHIFT     UINT32_C(16)
#define CX6_INIT_FW_REV_MAJOR_MASK      UINT32_C(0xFFFF0000)
#define CX6_INIT_FW_REV_MINOR_MASK      UINT32_C(0x0000FFFF)

/** Command interface revision and firmware sub-minor: cmdif_rev[31:16], fw_sub[15:0] */
#define CX6_INIT_CMDIF_REV_FW_SUB       UINT32_C(0x004)
#define CX6_INIT_CMDIF_REV_SHIFT        UINT32_C(16)
#define CX6_INIT_CMDIF_REV_MASK         UINT32_C(0xFFFF0000)
#define CX6_INIT_FW_SUB_MASK            UINT32_C(0x0000FFFF)

/** Command queue DMA address — high 32 bits */
#define CX6_INIT_CMDQ_ADDR_H            UINT32_C(0x010)

/** Command queue DMA address — low word: addr[31:12], log_sz[7:4], log_stride[3:0] */
#define CX6_INIT_CMDQ_ADDR_L_SZ         UINT32_C(0x014)
#define CX6_INIT_CMDQ_ADDR_L_MASK       UINT32_C(0xFFFFF000)
#define CX6_INIT_CMDQ_LOG_SZ_SHIFT      UINT32_C(4)
#define CX6_INIT_CMDQ_LOG_SZ_MASK       UINT32_C(0x000000F0)
#define CX6_INIT_CMDQ_LOG_STRIDE_MASK   UINT32_C(0x0000000F)

/** Command doorbell: write (1 << slot) to ring firmware */
#define CX6_INIT_CMD_DBELL              UINT32_C(0x018)

/** Initializing register: bit[31] = 1 means FW is still initializing */
#define CX6_INIT_INITIALIZING           UINT32_C(0x1FC)
#define CX6_INIT_INITIALIZING_BIT       UINT32_C(0x80000000)

/** Health buffer start offset */
#define CX6_INIT_HEALTH_BUFFER          UINT32_C(0x200)

/* ========================================================================= */
/*  UAR (User Access Region)                                                 */
/* ========================================================================= */

/** Blue-Flame offset within a UAR page */
#define CX6_UAR_BF_OFFSET               UINT32_C(0x800)

/** CQ doorbell offset within a UAR page */
#define CX6_UAR_CQ_DOORBELL             UINT32_C(0x20)

/** Number of blue-flame registers per UAR */
#define CX6_UAR_BFREGS_PER_UAR          UINT32_C(4)

/** Adapter page size (bytes) */
#define CX6_ADAPTER_PAGE_SIZE           UINT32_C(4096)

/* ========================================================================= */
/*  Command Interface Parameters                                             */
/* ========================================================================= */

/** Command interface revision expected by this driver */
#define CX6_CMDIF_REV                   UINT16_C(5)

/** Size of a single command slot in bytes */
#define CX6_CMD_SLOT_SIZE               UINT32_C(64)

/** Mailbox block data payload size in bytes */
#define CX6_MBOX_DATA_SIZE              UINT32_C(512)

/** Mailbox block total size in bytes (data + control) */
#define CX6_MBOX_BLOCK_SIZE             UINT32_C(576)

/** Maximum number of outstanding commands */
#define CX6_CMD_MAX_SLOTS               UINT32_C(32)

/** PCI transport type identifier */
#define CX6_PCI_TRANSPORT_TYPE          UINT8_C(7)

/* ========================================================================= */
/*  Queue Element Sizes                                                      */
/* ========================================================================= */

/** Work Queue Entry Basic Block size in bytes */
#define CX6_WQEBB_SIZE                  UINT32_C(64)

/** Completion Queue Entry size in bytes */
#define CX6_CQE_SIZE                    UINT32_C(64)

/** Event Queue Entry size in bytes */
#define CX6_EQE_SIZE                    UINT32_C(64)

/* ========================================================================= */
/*  WQE Segment Sizes                                                        */
/* ========================================================================= */

/** Control segment size in bytes */
#define CX6_WQE_CTRL_SEG_SIZE           UINT32_C(16)

/** Ethernet segment size in bytes */
#define CX6_WQE_ETH_SEG_SIZE            UINT32_C(16)

/** Data segment size in bytes */
#define CX6_WQE_DATA_SEG_SIZE           UINT32_C(16)

/* ========================================================================= */
/*  Checksum Offload Flags                                                   */
/* ========================================================================= */
/*
 * SAFETY RATIONALE: These flags are written into the WQE Ethernet segment
 * cs_flags field. The NIC uses them to decide which checksums to compute
 * in hardware. Incorrect values may cause silent data corruption on the wire.
 */

#define CX6_CS_FLAG_L3_INNER_CSUM       UINT8_C(0x10)
#define CX6_CS_FLAG_L4_INNER_CSUM       UINT8_C(0x20)
#define CX6_CS_FLAG_L3_CSUM             UINT8_C(0x40)
#define CX6_CS_FLAG_L4_CSUM             UINT8_C(0x80)

/* ========================================================================= */
/*  WQE Opcodes                                                              */
/* ========================================================================= */

#define CX6_WQE_OPCODE_NOP              UINT8_C(0x00)
#define CX6_WQE_OPCODE_SEND             UINT8_C(0x0A)
#define CX6_WQE_OPCODE_LSO              UINT8_C(0x0E)

/* ========================================================================= */
/*  Completion Event Mode                                                    */
/* ========================================================================= */

#define CX6_CE_ALWAYS                   UINT8_C(2)
#define CX6_CE_ALWAYS_EQE               UINT8_C(3)

/* ========================================================================= */
/*  Command Ownership Bits                                                   */
/* ========================================================================= */

#define CX6_CMD_OWNER_SW                UINT8_C(0)
#define CX6_CMD_OWNER_HW                UINT8_C(1)

/* ========================================================================= */
/*  Command Delivery Status Codes                                            */
/* ========================================================================= */
/*
 * SAFETY RATIONALE: These status codes are returned by the PCI command
 * transport layer. Any non-OK value indicates a transport-level failure
 * and must be treated as fatal for the current command.
 */

#define CX6_CMD_DELIVERY_OK             UINT8_C(0)
#define CX6_CMD_DELIVERY_SIG_ERR        UINT8_C(1)
#define CX6_CMD_DELIVERY_TOKEN_ERR      UINT8_C(2)
#define CX6_CMD_DELIVERY_BAD_BLOCK      UINT8_C(3)
#define CX6_CMD_DELIVERY_OUT_PTR        UINT8_C(4)
#define CX6_CMD_DELIVERY_IN_PTR         UINT8_C(5)
#define CX6_CMD_DELIVERY_FW_ERR         UINT8_C(6)
#define CX6_CMD_DELIVERY_IN_LEN         UINT8_C(7)
#define CX6_CMD_DELIVERY_OUT_LEN        UINT8_C(8)

/* ========================================================================= */
/*  Command Status Codes (Firmware-level)                                    */
/* ========================================================================= */

#define CX6_CMD_STATUS_OK               UINT8_C(0x00)
#define CX6_CMD_STATUS_INT_ERR          UINT8_C(0x01)
#define CX6_CMD_STATUS_BAD_OP           UINT8_C(0x02)
#define CX6_CMD_STATUS_BAD_PARAM        UINT8_C(0x03)
#define CX6_CMD_STATUS_BAD_SYS          UINT8_C(0x04)
#define CX6_CMD_STATUS_BAD_RES          UINT8_C(0x05)
#define CX6_CMD_STATUS_BUSY             UINT8_C(0x08)
#define CX6_CMD_STATUS_NOT_READY        UINT8_C(0x09)
#define CX6_CMD_STATUS_LIM_ERR          UINT8_C(0x0F)

#endif /* CX6_REGS_H */
