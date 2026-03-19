/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * cx6_priv.h — ConnectX-6 Dx private device structures shared across
 *              driver modules.
 *
 * Clean-room implementation derived from public hardware documentation.
 * NOT a Linux port — only hardware knowledge is used.
 *
 * MISRA C:2023 compliant: no bitfields for hardware access, fixed-width types,
 * no dynamic allocation, no recursion. Struct members use explicit padding
 * to document alignment requirements.
 *
 * Build paths:
 *   - Zephyr RTOS:  define CONFIG_ETH_CX6_DX (set via Kconfig)
 *   - Host testing: CONFIG_ETH_CX6_DX not defined; minimal stubs provided
 */

#ifndef CX6_PRIV_H
#define CX6_PRIV_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

#include "cx6_regs.h"
#include "cx6_cmd_if.h"
#include "cx6_desc.h"

/* ========================================================================= */
/*  Kconfig Defaults — Ring Sizes                                            */
/* ========================================================================= */
/*
 * These may be overridden by Kconfig (Zephyr build) or compiler defines
 * (host test build). All sizes must be powers of two.
 */

#ifndef CONFIG_ETH_CX6_DX_TX_RING_SIZE
#define CONFIG_ETH_CX6_DX_TX_RING_SIZE  64
#endif

#ifndef CONFIG_ETH_CX6_DX_RX_RING_SIZE
#define CONFIG_ETH_CX6_DX_RX_RING_SIZE  64
#endif

#ifndef CONFIG_ETH_CX6_DX_CQ_RING_SIZE
#define CONFIG_ETH_CX6_DX_CQ_RING_SIZE  128
#endif

#ifndef CONFIG_ETH_CX6_DX_EQ_RING_SIZE
#define CONFIG_ETH_CX6_DX_EQ_RING_SIZE  64
#endif

/* ========================================================================= */
/*  Platform Abstraction — Zephyr vs Host Test                               */
/* ========================================================================= */

#ifdef CONFIG_ETH_CX6_DX

/* Zephyr RTOS build path */
#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/net/net_if.h>
#include <zephyr/net/ethernet.h>
#include <zephyr/sys/util.h>

#ifdef CONFIG_PCIE
#include <zephyr/drivers/pcie/pcie.h>
#endif

#else /* Host test build path */

/*
 * Minimal type stubs for compiling and unit-testing on a POSIX host
 * without the Zephyr SDK. These provide layout-compatible placeholders
 * only — they are NOT functional Zephyr replacements.
 */

struct device {
    const char *name;
    void       *data;
};

struct net_if {
    void *unused;
};

struct k_work {
    uint32_t _reserved;
};

struct k_spinlock {
    uint32_t _reserved;
};

typedef struct {
    uint32_t _reserved;
} k_spinlock_key_t;

struct k_mutex {
    uint32_t _reserved;
};

struct k_sem {
    uint32_t _reserved;
};

#endif /* CONFIG_ETH_CX6_DX */

/* ========================================================================= */
/*  Device State Machine                                                     */
/* ========================================================================= */
/*
 * SAFETY RATIONALE: The state variable controls the driver lifecycle.
 * Transitions must be monotonically increasing during bring-up and only
 * jump to CX6_STATE_ERROR on failure. The state is checked before every
 * hardware operation to prevent use-after-teardown.
 */

typedef uint8_t cx6_state_t;

#define CX6_STATE_RESET                 ((cx6_state_t)0U)
#define CX6_STATE_PCIE_READY            ((cx6_state_t)1U)
#define CX6_STATE_FW_READY              ((cx6_state_t)2U)
#define CX6_STATE_CMDIF_READY           ((cx6_state_t)3U)
#define CX6_STATE_HCA_ENABLED           ((cx6_state_t)4U)
#define CX6_STATE_PAGES_GIVEN           ((cx6_state_t)5U)
#define CX6_STATE_HCA_INITED            ((cx6_state_t)6U)
#define CX6_STATE_RUNNING               ((cx6_state_t)7U)
#define CX6_STATE_ERROR                 ((cx6_state_t)255U)

/* ========================================================================= */
/*  Raw Wire-Format Types                                                    */
/* ========================================================================= */
/*
 * SAFETY RATIONALE: These types represent exact hardware data structures
 * shared between the CPU and the NIC via DMA. They are defined as byte
 * arrays (not C structs with typed fields) to guarantee:
 *   1. No compiler-inserted padding
 *   2. No endianness assumptions
 *   3. No bitfield layout portability issues
 * All field access goes through the byte-level helpers in cx6_cmd_if.h
 * and cx6_desc.h.
 */

typedef struct {
    uint8_t bytes[64];
} cx6_cmd_slot_t;

typedef struct {
    uint8_t bytes[576];
} cx6_mbox_block_t;

typedef struct {
    uint8_t bytes[64];
} cx6_wqebb_t;

typedef struct {
    uint8_t bytes[64];
} cx6_cqe_t;

typedef struct {
    uint8_t bytes[64];
} cx6_eqe_t;

/* ========================================================================= */
/*  Ring Metadata                                                            */
/* ========================================================================= */
/*
 * SAFETY RATIONALE: The ring metadata tracks producer/consumer indices
 * and the phase bit used for ownership detection. The mask field must
 * equal (size - 1) and size must be a power of two. Violating this
 * invariant causes index wrap-around bugs leading to DMA corruption.
 */

struct cx6_ring_meta {
    uint16_t size;          /* Number of entries (must be power of 2) */
    uint16_t mask;          /* size - 1, for fast modulo */
    uint16_t prod;          /* Producer index */
    uint16_t cons;          /* Consumer index */
    uint8_t  phase;         /* Current ownership phase (0 or 1) */
    uint8_t  reserved[3];   /* Explicit padding for alignment */
    uint64_t dma_addr;      /* DMA base address of ring buffer */
    uint32_t dbrec_value;   /* Last written doorbell record value */
};

/* ========================================================================= */
/*  Send Queue (SQ)                                                          */
/* ========================================================================= */

struct cx6_sq {
    struct cx6_ring_meta meta;
    cx6_wqebb_t         *wqes;          /* Pointer to WQE buffer array */
    uint32_t             sqn;           /* Send Queue Number (assigned by FW) */
    uint32_t             uar_db_off;    /* UAR doorbell offset for this SQ */
};

/* ========================================================================= */
/*  Receive Queue (RQ)                                                       */
/* ========================================================================= */

struct cx6_rq {
    struct cx6_ring_meta meta;
    cx6_wqebb_t         *wqes;          /* Pointer to WQE buffer array */
    uint32_t             rqn;           /* Receive Queue Number (assigned by FW) */
    uint32_t             uar_db_off;    /* UAR doorbell offset for this RQ */
};

/* ========================================================================= */
/*  Completion Queue (CQ)                                                    */
/* ========================================================================= */

struct cx6_cq {
    struct cx6_ring_meta meta;
    cx6_cqe_t           *cqes;          /* Pointer to CQE buffer array */
    uint32_t             cqn;           /* CQ Number (assigned by FW) */
    uint32_t             eqn;           /* Associated EQ Number */
    uint32_t             uar_db_off;    /* UAR CQ doorbell offset */
};

/* ========================================================================= */
/*  Event Queue (EQ)                                                         */
/* ========================================================================= */

struct cx6_eq {
    struct cx6_ring_meta meta;
    cx6_eqe_t           *eqes;          /* Pointer to EQE buffer array */
    uint32_t             eqn;           /* EQ Number (assigned by FW) */
    uint32_t             irq_num;       /* Interrupt number (MSI-X vector) */
};

/* ========================================================================= */
/*  Command Context                                                          */
/* ========================================================================= */
/*
 * SAFETY RATIONALE: The command context holds the DMA-coherent command
 * slots and mailbox blocks. Only one command may use a given slot at a
 * time. The token field provides sequence matching between commands and
 * completions to detect stale or misrouted responses.
 */

struct cx6_cmd_ctx {
    cx6_cmd_slot_t   slots[CX6_CMD_MAX_SLOTS];     /* Command slot array */
    cx6_mbox_block_t mbox_in;                       /* Input mailbox block */
    cx6_mbox_block_t mbox_out;                      /* Output mailbox block */
    uint64_t         slots_dma;                     /* DMA addr of slots[] */
    uint64_t         mbox_in_dma;                   /* DMA addr of mbox_in */
    uint64_t         mbox_out_dma;                  /* DMA addr of mbox_out */
    uint8_t          next_token;                    /* Rolling token counter */
    uint8_t          reserved[3];                   /* Explicit padding */
    struct k_mutex   lock;                          /* Serializes command submission */
};

/* ========================================================================= */
/*  MMIO Mapping                                                             */
/* ========================================================================= */

struct cx6_mmio {
    uintptr_t bar0_vaddr;   /* Virtual address of BAR0 init segment */
    uintptr_t uar_vaddr;    /* Virtual address of UAR page */
    uint32_t  bar0_size;    /* BAR0 mapped size in bytes */
    uint32_t  uar_size;     /* UAR mapped size in bytes */
};

/* ========================================================================= */
/*  Top-Level Device Structure                                               */
/* ========================================================================= */
/*
 * SAFETY RATIONALE: This is the single allocation-free device context.
 * It must be statically allocated (one per NIC instance) and zero-
 * initialized before use. The state field gates all operations; the
 * lock protects concurrent access from ISR and thread context.
 *
 * MAC address is stored in network byte order (big-endian) in mac[6]
 * with 2 bytes of explicit padding to maintain 4-byte alignment.
 */

struct cx6_dev {
    /* Zephyr integration */
    const struct device *zdev;          /* Back-pointer to Zephyr device */
    struct net_if       *iface;         /* Associated network interface */

    /* PCIe bus/device/function address */
#ifdef CONFIG_PCIE
    pcie_bdf_t           pcie_bdf;      /* PCIe BDF from enumeration */
#else
    uint32_t             pcie_bdf;      /* PCIe BDF stub for non-PCIe builds */
#endif

    /* MMIO regions */
    struct cx6_mmio      mmio;

    /* Command interface */
    struct cx6_cmd_ctx   cmd;

    /* Event queue (shared for all event types) */
    struct cx6_eq        eq;

    /* Completion queues */
    struct cx6_cq        tx_cq;
    struct cx6_cq        rx_cq;

    /* Data-path queues */
    struct cx6_sq        tx_sq;
    struct cx6_rq        rx_rq;

    /* Deferred interrupt processing */
    struct k_work        irq_work;

    /* Device-wide lock */
    struct k_spinlock    lock;

    /* Network identity */
    uint8_t              mac[6];        /* MAC address (network byte order) */
    uint8_t              pad[2];        /* Explicit padding for alignment */

    /* State and status */
    cx6_state_t          state;         /* Current lifecycle state */
    bool                 link_up;       /* true if link is detected */
    uint8_t              state_pad[2];  /* Padding after bool+state for alignment */

    /* Firmware info */
    uint32_t             fw_rev;        /* Firmware revision (composite) */
    uint16_t             cmdif_rev;     /* Command interface revision */
    uint16_t             fw_rev_pad;    /* Explicit padding */

    /* Resource handles (assigned by firmware) */
    uint32_t             pd_num;        /* Protection Domain number */
    uint32_t             td_num;        /* Transport Domain number */
    uint32_t             uar_num;       /* UAR number */
    uint32_t             tisn;          /* Transport Interface Send number */
};

/* ========================================================================= */
/*  Static Ring Buffer Arrays                                                */
/* ========================================================================= */
/*
 * SAFETY RATIONALE: No dynamic memory allocation is used. All ring
 * buffers are sized at compile time via Kconfig. The arrays below are
 * extern declarations; the actual storage is defined once in the
 * driver's .c translation unit.
 *
 * Each ring size macro must be a power of two. A compile-time check
 * is performed using _Static_assert (C11).
 */

_Static_assert(
    (CONFIG_ETH_CX6_DX_TX_RING_SIZE & (CONFIG_ETH_CX6_DX_TX_RING_SIZE - 1)) == 0,
    "TX ring size must be a power of 2");

_Static_assert(
    (CONFIG_ETH_CX6_DX_RX_RING_SIZE & (CONFIG_ETH_CX6_DX_RX_RING_SIZE - 1)) == 0,
    "RX ring size must be a power of 2");

_Static_assert(
    (CONFIG_ETH_CX6_DX_CQ_RING_SIZE & (CONFIG_ETH_CX6_DX_CQ_RING_SIZE - 1)) == 0,
    "CQ ring size must be a power of 2");

_Static_assert(
    (CONFIG_ETH_CX6_DX_EQ_RING_SIZE & (CONFIG_ETH_CX6_DX_EQ_RING_SIZE - 1)) == 0,
    "EQ ring size must be a power of 2");

/* ========================================================================= */
/*  Inline State Helpers                                                     */
/* ========================================================================= */

static inline bool cx6_state_at_least(const struct cx6_dev *dev,
                                      cx6_state_t required)
{
    return (dev->state != CX6_STATE_ERROR) && (dev->state >= required);
}

static inline bool cx6_state_is_error(const struct cx6_dev *dev)
{
    return dev->state == CX6_STATE_ERROR;
}

#endif /* CX6_PRIV_H */
