/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * cx6_queue.c — ConnectX-6 Dx queue management: SQ/RQ/CQ/EQ creation,
 *               WQE construction, CQE parsing, and doorbell ringing.
 *
 * Clean-room implementation derived from public hardware documentation.
 * NOT a Linux port — only hardware knowledge is used.
 *
 * MISRA C:2023 compliant: no bitfields for hardware access, fixed-width types,
 * no dynamic allocation, no recursion. Single return point per function.
 */

#include "cx6_queue.h"
#include "cx6_priv.h"
#include "cx6_regs.h"
#include "cx6_desc.h"
#include "cx6_cmd_if.h"
#include "cx6_device.h"
#include "cx6_pcie.h"

#include <string.h>

#ifdef CONFIG_ETH_CX6_DX

#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>

LOG_MODULE_REGISTER(cx6_queue, CONFIG_ETH_CX6_DX_LOG_LEVEL);

#else

#define LOG_ERR(...)   do { (void)0; } while (0)
#define LOG_WRN(...)   do { (void)0; } while (0)
#define LOG_INF(...)   do { (void)0; } while (0)
#define LOG_DBG(...)   do { (void)0; } while (0)

#ifndef EINVAL
#define EINVAL  22
#endif
#ifndef EIO
#define EIO     5
#endif
#ifndef EAGAIN
#define EAGAIN  11
#endif
#ifndef ENOSPC
#define ENOSPC  28
#endif

#endif /* CONFIG_ETH_CX6_DX */

/* ========================================================================= */
/*  Kconfig Defaults                                                         */
/* ========================================================================= */

#ifndef CONFIG_ETH_CX6_DX_TX_RING_SIZE
#define CONFIG_ETH_CX6_DX_TX_RING_SIZE  64
#endif

#ifndef CONFIG_ETH_CX6_DX_RX_RING_SIZE
#define CONFIG_ETH_CX6_DX_RX_RING_SIZE  64
#endif

#ifndef CONFIG_ETH_CX6_DX_CQ_SIZE
#define CONFIG_ETH_CX6_DX_CQ_SIZE       128
#endif

#ifndef CONFIG_ETH_CX6_DX_EQ_SIZE
#define CONFIG_ETH_CX6_DX_EQ_SIZE        64
#endif

#ifndef CONFIG_ETH_CX6_DX_TX_BUF_SIZE
#define CONFIG_ETH_CX6_DX_TX_BUF_SIZE   1600
#endif

#ifndef CONFIG_ETH_CX6_DX_RX_BUF_SIZE
#define CONFIG_ETH_CX6_DX_RX_BUF_SIZE   1600
#endif

#ifndef CONFIG_ETH_CX6_DX_POLL_BUDGET
#define CONFIG_ETH_CX6_DX_POLL_BUDGET    32
#endif

/* ========================================================================= */
/*  Static DMA-safe Ring Buffers                                             */
/* ========================================================================= */
/*
 * SAFETY RATIONALE: No dynamic memory allocation. All ring buffers, data
 * buffers, and doorbell records are statically allocated with DMA-safe
 * alignment. Ring sizes are validated at compile time in cx6_priv.h.
 */

static cx6_wqebb_t sq_wqe_ring[CONFIG_ETH_CX6_DX_TX_RING_SIZE]
    __attribute__((aligned(4096)));

static cx6_wqebb_t rq_wqe_ring[CONFIG_ETH_CX6_DX_RX_RING_SIZE]
    __attribute__((aligned(4096)));

static cx6_cqe_t tx_cq_ring[CONFIG_ETH_CX6_DX_CQ_SIZE]
    __attribute__((aligned(4096)));

static cx6_cqe_t rx_cq_ring[CONFIG_ETH_CX6_DX_CQ_SIZE]
    __attribute__((aligned(4096)));

static cx6_eqe_t eq_ring[CONFIG_ETH_CX6_DX_EQ_SIZE]
    __attribute__((aligned(4096)));

/* TX/RX DMA data buffers */
static uint8_t tx_data_bufs[CONFIG_ETH_CX6_DX_TX_RING_SIZE]
                            [CONFIG_ETH_CX6_DX_TX_BUF_SIZE]
    __attribute__((aligned(64)));

static uint8_t rx_data_bufs[CONFIG_ETH_CX6_DX_RX_RING_SIZE]
                            [CONFIG_ETH_CX6_DX_RX_BUF_SIZE]
    __attribute__((aligned(64)));

/* Doorbell records (8 bytes each, 64-byte aligned for cache coherency) */
static uint32_t sq_dbrec[2]    __attribute__((aligned(64)));
static uint32_t rq_dbrec[2]    __attribute__((aligned(64)));
static uint32_t tx_cq_dbrec[2] __attribute__((aligned(64)));
static uint32_t rx_cq_dbrec[2] __attribute__((aligned(64)));

/* ========================================================================= */
/*  Internal: Ring Index Helpers                                             */
/* ========================================================================= */
/*
 * SAFETY RATIONALE: All ring index arithmetic uses the mask field to wrap
 * indices. This prevents out-of-bounds access as long as size is a power
 * of two (validated by _Static_assert in cx6_priv.h).
 */

static inline uint16_t ring_idx(const struct cx6_ring_meta *meta,
                                uint16_t idx)
{
    return idx & meta->mask;
}

static inline uint16_t ring_count(const struct cx6_ring_meta *meta)
{
    return (uint16_t)(meta->prod - meta->cons);
}

static inline bool ring_full(const struct cx6_ring_meta *meta)
{
    return ring_count(meta) >= meta->size;
}

static inline bool ring_empty(const struct cx6_ring_meta *meta)
{
    return meta->prod == meta->cons;
}

/* ========================================================================= */
/*  Internal: Initialize ring metadata                                       */
/* ========================================================================= */

static void ring_meta_init(struct cx6_ring_meta *meta, uint16_t size,
                           uint64_t dma_addr)
{
    meta->size       = size;
    meta->mask       = (uint16_t)(size - 1U);
    meta->prod       = 0U;
    meta->cons       = 0U;
    meta->phase      = 1U;  /* Initial phase = 1 (SW convention) */
    meta->reserved[0] = 0U;
    meta->reserved[1] = 0U;
    meta->reserved[2] = 0U;
    meta->dma_addr   = dma_addr;
    meta->dbrec_value = 0U;
}

/* ========================================================================= */
/*  Internal: Log2 for power-of-two values                                   */
/* ========================================================================= */

static uint8_t log2_u16(uint16_t val)
{
    uint8_t result = 0U;
    uint16_t v = val;

    while (v > 1U) {
        v >>= 1U;
        result++;
    }
    return result;
}

/* ========================================================================= */
/*  Internal: Create EQ via firmware command                                 */
/* ========================================================================= */

static int32_t cx6_create_eq_hw(struct cx6_dev *dev)
{
    int32_t ret = 0;
    uint8_t in[8];
    uint8_t out[16];

    if (dev == NULL) {
        ret = -EINVAL;
        goto out_label;
    }

    (void)memset(in, 0, sizeof(in));
    (void)memset(out, 0, sizeof(out));

    /* Encode: log_eq_size in bits [4:0], event_bitmask follows */
    in[0] = log2_u16((uint16_t)CONFIG_ETH_CX6_DX_EQ_SIZE);

    ret = cx6_cmd_exec(dev, CX6_CMD_CREATE_EQ, 0U, in, 8U, out, 16U);
    if (ret != 0) {
        LOG_ERR("CREATE_EQ failed: %d", ret);
        goto out_label;
    }

    dev->eq.eqn = cx6_get_be32(&out[8]) & UINT32_C(0x000000FF);
    LOG_INF("EQ created: eqn=%u", dev->eq.eqn);

out_label:
    return ret;
}

/* ========================================================================= */
/*  Internal: Create CQ via firmware command                                 */
/* ========================================================================= */

static int32_t cx6_create_cq_hw(struct cx6_dev *dev, struct cx6_cq *cq,
                                const char *name)
{
    int32_t ret = 0;
    uint8_t in[8];
    uint8_t out[16];

    (void)name;  /* Used by LOG_INF in Zephyr builds */

    if ((dev == NULL) || (cq == NULL)) {
        ret = -EINVAL;
        goto out_label;
    }

    (void)memset(in, 0, sizeof(in));
    (void)memset(out, 0, sizeof(out));

    in[0] = log2_u16(cq->meta.size);

    ret = cx6_cmd_exec(dev, CX6_CMD_CREATE_CQ, 0U, in, 8U, out, 16U);
    if (ret != 0) {
        LOG_ERR("CREATE_CQ failed: %d", ret);
        goto out_label;
    }

    cq->cqn = cx6_get_be32(&out[8]) & UINT32_C(0x00FFFFFF);
    cq->eqn = dev->eq.eqn;
    LOG_INF("CQ created: cqn=%u", cq->cqn);

out_label:
    return ret;
}

/* ========================================================================= */
/*  Internal: Create SQ via firmware command                                 */
/* ========================================================================= */

static int32_t cx6_create_sq_hw(struct cx6_dev *dev)
{
    int32_t ret = 0;
    uint8_t in[8];
    uint8_t out[16];

    if (dev == NULL) {
        ret = -EINVAL;
        goto out_label;
    }

    (void)memset(in, 0, sizeof(in));
    (void)memset(out, 0, sizeof(out));

    in[0] = log2_u16(dev->tx_sq.meta.size);

    ret = cx6_cmd_exec(dev, CX6_CMD_CREATE_SQ, 0U, in, 8U, out, 16U);
    if (ret != 0) {
        LOG_ERR("CREATE_SQ failed: %d", ret);
        goto out_label;
    }

    dev->tx_sq.sqn = cx6_get_be32(&out[8]) & UINT32_C(0x00FFFFFF);
    LOG_INF("SQ created: sqn=%u", dev->tx_sq.sqn);

    /* Transition SQ from RST to RDY */
    (void)memset(in, 0, sizeof(in));
    cx6_put_be32(&in[0], dev->tx_sq.sqn);
    ret = cx6_cmd_exec(dev, CX6_CMD_MODIFY_SQ, 0U, in, 8U, NULL, 0U);
    if (ret != 0) {
        LOG_ERR("MODIFY_SQ (RST->RDY) failed: %d", ret);
    }

out_label:
    return ret;
}

/* ========================================================================= */
/*  Internal: Create RQ via firmware command                                 */
/* ========================================================================= */

static int32_t cx6_create_rq_hw(struct cx6_dev *dev)
{
    int32_t ret = 0;
    uint8_t in[8];
    uint8_t out[16];

    if (dev == NULL) {
        ret = -EINVAL;
        goto out_label;
    }

    (void)memset(in, 0, sizeof(in));
    (void)memset(out, 0, sizeof(out));

    in[0] = log2_u16(dev->rx_rq.meta.size);

    ret = cx6_cmd_exec(dev, CX6_CMD_CREATE_RQ, 0U, in, 8U, out, 16U);
    if (ret != 0) {
        LOG_ERR("CREATE_RQ failed: %d", ret);
        goto out_label;
    }

    dev->rx_rq.rqn = cx6_get_be32(&out[8]) & UINT32_C(0x00FFFFFF);
    LOG_INF("RQ created: rqn=%u", dev->rx_rq.rqn);

    /* Transition RQ from RST to RDY */
    (void)memset(in, 0, sizeof(in));
    cx6_put_be32(&in[0], dev->rx_rq.rqn);
    ret = cx6_cmd_exec(dev, CX6_CMD_MODIFY_RQ, 0U, in, 8U, NULL, 0U);
    if (ret != 0) {
        LOG_ERR("MODIFY_RQ (RST->RDY) failed: %d", ret);
    }

out_label:
    return ret;
}

/* ========================================================================= */
/*  cx6_queue_init                                                           */
/* ========================================================================= */
/*
 * SAFETY RATIONALE: Queue initialization follows a strict order: EQ first
 * (needed by CQs), then CQs (needed by SQ/RQ), then SQ and RQ. On failure,
 * teardown proceeds in reverse to destroy only successfully created queues.
 */

int32_t cx6_queue_init(struct cx6_dev *dev)
{
    int32_t ret = 0;

    if (dev == NULL) {
        ret = -EINVAL;
        goto out;
    }

    /* Zero all ring buffers */
    (void)memset(sq_wqe_ring, 0, sizeof(sq_wqe_ring));
    (void)memset(rq_wqe_ring, 0, sizeof(rq_wqe_ring));
    (void)memset(tx_cq_ring, 0, sizeof(tx_cq_ring));
    (void)memset(rx_cq_ring, 0, sizeof(rx_cq_ring));
    (void)memset(eq_ring, 0, sizeof(eq_ring));
    (void)memset(tx_data_bufs, 0, sizeof(tx_data_bufs));
    (void)memset(rx_data_bufs, 0, sizeof(rx_data_bufs));
    (void)memset(sq_dbrec, 0, sizeof(sq_dbrec));
    (void)memset(rq_dbrec, 0, sizeof(rq_dbrec));
    (void)memset(tx_cq_dbrec, 0, sizeof(tx_cq_dbrec));
    (void)memset(rx_cq_dbrec, 0, sizeof(rx_cq_dbrec));

    /* Initialize ring metadata */
    ring_meta_init(&dev->eq.meta,
                   (uint16_t)CONFIG_ETH_CX6_DX_EQ_SIZE,
                   (uint64_t)(uintptr_t)eq_ring);
    dev->eq.eqes = eq_ring;

    ring_meta_init(&dev->tx_cq.meta,
                   (uint16_t)CONFIG_ETH_CX6_DX_CQ_SIZE,
                   (uint64_t)(uintptr_t)tx_cq_ring);
    dev->tx_cq.cqes = tx_cq_ring;
    dev->tx_cq.uar_db_off = CX6_UAR_CQ_DOORBELL;

    ring_meta_init(&dev->rx_cq.meta,
                   (uint16_t)CONFIG_ETH_CX6_DX_CQ_SIZE,
                   (uint64_t)(uintptr_t)rx_cq_ring);
    dev->rx_cq.cqes = rx_cq_ring;
    dev->rx_cq.uar_db_off = CX6_UAR_CQ_DOORBELL;

    ring_meta_init(&dev->tx_sq.meta,
                   (uint16_t)CONFIG_ETH_CX6_DX_TX_RING_SIZE,
                   (uint64_t)(uintptr_t)sq_wqe_ring);
    dev->tx_sq.wqes = sq_wqe_ring;
    dev->tx_sq.uar_db_off = CX6_UAR_BF_OFFSET;

    ring_meta_init(&dev->rx_rq.meta,
                   (uint16_t)CONFIG_ETH_CX6_DX_RX_RING_SIZE,
                   (uint64_t)(uintptr_t)rq_wqe_ring);
    dev->rx_rq.wqes = rq_wqe_ring;
    dev->rx_rq.uar_db_off = CX6_UAR_BF_OFFSET;

    /* Create EQ */
    ret = cx6_create_eq_hw(dev);
    if (ret != 0) {
        goto err_eq;
    }

    /* Create TX CQ */
    ret = cx6_create_cq_hw(dev, &dev->tx_cq, "TX");
    if (ret != 0) {
        goto err_tx_cq;
    }

    /* Create RX CQ */
    ret = cx6_create_cq_hw(dev, &dev->rx_cq, "RX");
    if (ret != 0) {
        goto err_rx_cq;
    }

    /* Create SQ */
    ret = cx6_create_sq_hw(dev);
    if (ret != 0) {
        goto err_sq;
    }

    /* Create RQ */
    ret = cx6_create_rq_hw(dev);
    if (ret != 0) {
        goto err_rq;
    }

    /* Prepost all RX buffers */
    ret = cx6_rq_post_buffers(dev);
    if (ret < 0) {
        LOG_WRN("RX buffer prepost returned: %d", ret);
    }

    LOG_INF("Queue init complete");
    goto out;

    /* Reverse-order teardown */
err_rq:
    (void)cx6_cmd_exec(dev, CX6_CMD_DESTROY_SQ, 0U, NULL, 0U, NULL, 0U);
err_sq:
    (void)cx6_cmd_exec(dev, CX6_CMD_DESTROY_CQ, 0U, NULL, 0U, NULL, 0U);
err_rx_cq:
    (void)cx6_cmd_exec(dev, CX6_CMD_DESTROY_CQ, 0U, NULL, 0U, NULL, 0U);
err_tx_cq:
    (void)cx6_cmd_exec(dev, CX6_CMD_DESTROY_EQ, 0U, NULL, 0U, NULL, 0U);
err_eq:
    dev->state = CX6_STATE_ERROR;

out:
    return ret;
}

/* ========================================================================= */
/*  cx6_sq_post_tx — Post a transmit WQE                                     */
/* ========================================================================= */
/*
 * SAFETY RATIONALE: This function copies packet data into a DMA-safe static
 * buffer, then builds a WQE with control, ethernet, and data segments.
 * The producer index is advanced only after the WQE is fully written and
 * the doorbell is rung. The SQ is checked for fullness before posting.
 */

int32_t cx6_sq_post_tx(struct cx6_dev *dev, const uint8_t *data, uint16_t len)
{
    int32_t  ret      = 0;
    uint16_t slot_idx = 0U;
    uint8_t *wqe      = NULL;
    uint64_t buf_dma  = 0U;
    uint32_t db_val   = 0U;

    if ((dev == NULL) || (data == NULL)) {
        ret = -EINVAL;
        goto out;
    }

    if (len == 0U) {
        ret = -EINVAL;
        goto out;
    }

    if ((uint32_t)len > (uint32_t)CONFIG_ETH_CX6_DX_TX_BUF_SIZE) {
        LOG_WRN("TX frame too large: %u > %u",
                (uint32_t)len, (uint32_t)CONFIG_ETH_CX6_DX_TX_BUF_SIZE);
        ret = -EINVAL;
        goto out;
    }

    if (ring_full(&dev->tx_sq.meta)) {
        ret = -ENOSPC;
        goto out;
    }

    slot_idx = ring_idx(&dev->tx_sq.meta, dev->tx_sq.meta.prod);

    /* Copy frame data to DMA-safe buffer */
    (void)memcpy(tx_data_bufs[slot_idx], data, (size_t)len);
    buf_dma = (uint64_t)(uintptr_t)tx_data_bufs[slot_idx];

    /* Build WQE */
    wqe = dev->tx_sq.wqes[slot_idx].bytes;
    (void)memset(wqe, 0, CX6_WQEBB_SIZE);

    /* Control segment (bytes 0-15): opcode=SEND, 3 data segments total */
    cx6_wqe_ctrl_set(
        &wqe[0],                                      /* seg start */
        CX6_WQE_OPCODE_SEND,                          /* opcode */
        0U,                                            /* opmod */
        dev->tx_sq.meta.prod,                          /* wqe_idx */
        dev->tx_sq.sqn,                                /* qpn/sqn */
        3U,                                            /* ds_count: ctrl+eth+data */
        CX6_CE_ALWAYS,                                 /* ce */
        dev->tisn                                      /* TIS number */
    );

    /* Ethernet segment (bytes 16-31): clear, no inline, no offloads */
    cx6_wqe_eth_clear(&wqe[CX6_WQE_CTRL_SEG_SIZE]);

    /* Data segment (bytes 32-47): point to DMA buffer */
    cx6_wqe_data_set(
        &wqe[CX6_WQE_CTRL_SEG_SIZE + CX6_WQE_ETH_SEG_SIZE],
        (uint32_t)len,      /* byte_count */
        0U,                 /* lkey = 0 (reserved/implicit) */
        buf_dma             /* DMA address */
    );

    /* Memory barrier: ensure WQE is fully written before doorbell */
    __asm__ volatile("" ::: "memory");

    /* Advance producer */
    dev->tx_sq.meta.prod++;

    /* Update doorbell record */
    db_val = (uint32_t)dev->tx_sq.meta.prod;
    sq_dbrec[0] = db_val;

    /* Ring SQ doorbell via UAR */
    cx6_mmio_write32(dev->mmio.uar_vaddr,
                     dev->tx_sq.uar_db_off,
                     db_val);

    LOG_DBG("TX posted: slot=%u len=%u prod=%u",
            (uint32_t)slot_idx, (uint32_t)len,
            (uint32_t)dev->tx_sq.meta.prod);

out:
    return ret;
}

/* ========================================================================= */
/*  cx6_cq_poll_tx — Poll TX completion queue                                */
/* ========================================================================= */

int32_t cx6_cq_poll_tx(struct cx6_dev *dev)
{
    int32_t  completions = 0;
    int32_t  budget      = (int32_t)CONFIG_ETH_CX6_DX_POLL_BUDGET;
    uint16_t cq_idx      = 0U;
    uint8_t *cqe         = NULL;
    uint8_t  owner       = 0U;
    uint16_t wqe_counter = 0U;

    if (dev == NULL) {
        completions = -EINVAL;
        goto out;
    }

    while (completions < budget) {
        cq_idx = ring_idx(&dev->tx_cq.meta, dev->tx_cq.meta.cons);
        cqe = dev->tx_cq.cqes[cq_idx].bytes;

        /* Check owner bit against expected phase */
        owner = cx6_cqe_get_owner(cqe);
        if (owner != dev->tx_cq.meta.phase) {
            break;  /* CQ is empty */
        }

        /* Parse CQE */
        wqe_counter = cx6_cqe_get_wqe_counter(cqe);

        /* Advance TX SQ consumer based on WQE counter */
        dev->tx_sq.meta.cons = (uint16_t)(wqe_counter + 1U);

        /* Advance CQ consumer */
        dev->tx_cq.meta.cons++;
        if (ring_idx(&dev->tx_cq.meta, dev->tx_cq.meta.cons) == 0U) {
            dev->tx_cq.meta.phase ^= 1U;
        }

        completions++;
    }

    /* Update CQ doorbell record to arm for next interrupt */
    if (completions > 0) {
        tx_cq_dbrec[0] = (uint32_t)dev->tx_cq.meta.cons;
    }

out:
    return completions;
}

/* ========================================================================= */
/*  cx6_rq_post_buffers — Post receive buffers to the RQ                     */
/* ========================================================================= */
/*
 * SAFETY RATIONALE: Each RX buffer is a statically allocated DMA-safe region.
 * The WQE data segment points to the physical address of the static buffer.
 * The RQ producer index is updated and the doorbell is rung to notify the NIC.
 */

int32_t cx6_rq_post_buffers(struct cx6_dev *dev)
{
    int32_t  posted   = 0;
    uint16_t slot_idx = 0U;
    uint8_t *wqe      = NULL;
    uint64_t buf_dma  = 0U;
    uint32_t db_val   = 0U;

    if (dev == NULL) {
        posted = -EINVAL;
        goto out;
    }

    while (!ring_full(&dev->rx_rq.meta)) {
        slot_idx = ring_idx(&dev->rx_rq.meta, dev->rx_rq.meta.prod);

        wqe = dev->rx_rq.wqes[slot_idx].bytes;
        (void)memset(wqe, 0, CX6_WQEBB_SIZE);

        buf_dma = (uint64_t)(uintptr_t)rx_data_bufs[slot_idx];

        /* RQ WQE: single data segment pointing to RX buffer */
        cx6_wqe_data_set(
            wqe,
            (uint32_t)CONFIG_ETH_CX6_DX_RX_BUF_SIZE,
            0U,         /* lkey = 0 (implicit) */
            buf_dma
        );

        dev->rx_rq.meta.prod++;
        posted++;
    }

    if (posted > 0) {
        /* Memory barrier before doorbell */
        __asm__ volatile("" ::: "memory");

        /* Update doorbell record */
        db_val = (uint32_t)dev->rx_rq.meta.prod;
        rq_dbrec[0] = db_val;

        /* Ring RQ doorbell */
        cx6_mmio_write32(dev->mmio.uar_vaddr,
                         dev->rx_rq.uar_db_off,
                         db_val);

        LOG_DBG("RX posted: %d buffers, prod=%u",
                posted, (uint32_t)dev->rx_rq.meta.prod);
    }

out:
    return posted;
}

/* ========================================================================= */
/*  cx6_cq_poll_rx — Poll RX completion queue for one packet                 */
/* ========================================================================= */

int32_t cx6_cq_poll_rx(struct cx6_dev *dev, uint8_t *buf,
                       uint16_t buf_size, uint16_t *rx_len)
{
    int32_t  ret       = 0;
    uint16_t cq_idx    = 0U;
    uint8_t *cqe       = NULL;
    uint8_t  owner     = 0U;
    uint32_t byte_count = 0U;
    uint16_t wqe_counter = 0U;
    uint16_t rq_idx    = 0U;

    if ((dev == NULL) || (buf == NULL) || (rx_len == NULL)) {
        ret = -EINVAL;
        goto out;
    }

    *rx_len = 0U;

    cq_idx = ring_idx(&dev->rx_cq.meta, dev->rx_cq.meta.cons);
    cqe = dev->rx_cq.cqes[cq_idx].bytes;

    /* Check owner bit */
    owner = cx6_cqe_get_owner(cqe);
    if (owner != dev->rx_cq.meta.phase) {
        ret = -EAGAIN;  /* No CQE available */
        goto out;
    }

    /* Parse CQE */
    byte_count  = cx6_cqe_get_byte_count(cqe);
    wqe_counter = cx6_cqe_get_wqe_counter(cqe);

    if (byte_count == 0U) {
        ret = -EIO;
        goto out;
    }

    if ((uint16_t)byte_count > buf_size) {
        LOG_WRN("RX frame truncated: %u > %u", byte_count, (uint32_t)buf_size);
        byte_count = (uint32_t)buf_size;
    }

    /* Copy data from RX DMA buffer to output */
    rq_idx = ring_idx(&dev->rx_rq.meta, wqe_counter);
    (void)memcpy(buf, rx_data_bufs[rq_idx], (size_t)byte_count);
    *rx_len = (uint16_t)byte_count;

    /* Advance RQ consumer */
    dev->rx_rq.meta.cons = (uint16_t)(wqe_counter + 1U);

    /* Advance CQ consumer and toggle phase at wrap */
    dev->rx_cq.meta.cons++;
    if (ring_idx(&dev->rx_cq.meta, dev->rx_cq.meta.cons) == 0U) {
        dev->rx_cq.meta.phase ^= 1U;
    }

    /* Update CQ doorbell record */
    rx_cq_dbrec[0] = (uint32_t)dev->rx_cq.meta.cons;

    LOG_DBG("RX completed: len=%u wqe_counter=%u",
            byte_count, (uint32_t)wqe_counter);

out:
    return ret;
}

/* ========================================================================= */
/*  cx6_eq_poll — Poll event queue                                           */
/* ========================================================================= */

int32_t cx6_eq_poll(struct cx6_dev *dev)
{
    int32_t  events    = 0;
    uint16_t eq_idx    = 0U;
    uint8_t *eqe       = NULL;
    uint8_t  owner     = 0U;
    uint8_t  event_type = 0U;
    int32_t  budget    = (int32_t)CONFIG_ETH_CX6_DX_POLL_BUDGET;

    if (dev == NULL) {
        events = -EINVAL;
        goto out;
    }

    while (events < budget) {
        eq_idx = ring_idx(&dev->eq.meta, dev->eq.meta.cons);
        eqe = dev->eq.eqes[eq_idx].bytes;

        owner = cx6_eqe_get_owner(eqe);
        if (owner != dev->eq.meta.phase) {
            break;  /* EQ is empty */
        }

        event_type = cx6_eqe_get_event_type(eqe);

        switch (event_type) {
        case CX6_EVENT_TYPE_COMP:
            /* Completion event — handled by CQ polling */
            break;
        case CX6_EVENT_TYPE_CMD_COMPLETION:
            LOG_DBG("Command completion event");
            break;
        case CX6_EVENT_TYPE_PAGE_REQUEST:
            LOG_WRN("Page request event — not handled in MVP");
            break;
        case CX6_EVENT_TYPE_CQ_ERROR:
            LOG_ERR("CQ error event");
            break;
        default:
            LOG_DBG("Unknown event type: 0x%02x", (uint32_t)event_type);
            break;
        }

        /* Advance EQ consumer and toggle phase at wrap */
        dev->eq.meta.cons++;
        if (ring_idx(&dev->eq.meta, dev->eq.meta.cons) == 0U) {
            dev->eq.meta.phase ^= 1U;
        }

        events++;
    }

out:
    return events;
}

/* ========================================================================= */
/*  cx6_queue_deinit — Destroy all queues                                    */
/* ========================================================================= */

void cx6_queue_deinit(struct cx6_dev *dev)
{
    uint8_t in[8];

    if (dev == NULL) {
        goto out;
    }

    LOG_INF("Queue deinit starting");

    /* Destroy SQ */
    if (dev->tx_sq.sqn != 0U) {
        (void)memset(in, 0, sizeof(in));
        cx6_put_be32(&in[0], dev->tx_sq.sqn);
        (void)cx6_cmd_exec(dev, CX6_CMD_DESTROY_SQ, 0U, in, 8U, NULL, 0U);
        dev->tx_sq.sqn = 0U;
    }

    /* Destroy RQ */
    if (dev->rx_rq.rqn != 0U) {
        (void)memset(in, 0, sizeof(in));
        cx6_put_be32(&in[0], dev->rx_rq.rqn);
        (void)cx6_cmd_exec(dev, CX6_CMD_DESTROY_RQ, 0U, in, 8U, NULL, 0U);
        dev->rx_rq.rqn = 0U;
    }

    /* Destroy TX CQ */
    if (dev->tx_cq.cqn != 0U) {
        (void)memset(in, 0, sizeof(in));
        cx6_put_be32(&in[0], dev->tx_cq.cqn);
        (void)cx6_cmd_exec(dev, CX6_CMD_DESTROY_CQ, 0U, in, 8U, NULL, 0U);
        dev->tx_cq.cqn = 0U;
    }

    /* Destroy RX CQ */
    if (dev->rx_cq.cqn != 0U) {
        (void)memset(in, 0, sizeof(in));
        cx6_put_be32(&in[0], dev->rx_cq.cqn);
        (void)cx6_cmd_exec(dev, CX6_CMD_DESTROY_CQ, 0U, in, 8U, NULL, 0U);
        dev->rx_cq.cqn = 0U;
    }

    /* Destroy EQ */
    if (dev->eq.eqn != 0U) {
        (void)memset(in, 0, sizeof(in));
        cx6_put_be32(&in[0], dev->eq.eqn);
        (void)cx6_cmd_exec(dev, CX6_CMD_DESTROY_EQ, 0U, in, 8U, NULL, 0U);
        dev->eq.eqn = 0U;
    }

    LOG_INF("Queue deinit complete");

out:
    return;
}
