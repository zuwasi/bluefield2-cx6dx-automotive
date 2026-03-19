/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * cx6_interrupt.c — ConnectX-6 Dx interrupt handling implementation: ISR
 *                   top-half, deferred bottom-half, and IRQ lifecycle.
 *
 * Clean-room implementation derived from public hardware documentation.
 * NOT a Linux port — only hardware knowledge is used.
 *
 * MISRA C:2023 compliant: no bitfields for hardware access, fixed-width types,
 * no dynamic allocation, no recursion.  Single return point per function
 * (goto-cleanup pattern where needed).
 */

#include "cx6_interrupt.h"
#include "cx6_priv.h"
#include "cx6_regs.h"
#include "cx6_queue.h"
#include "cx6_pcie.h"

#ifdef CONFIG_ETH_CX6_DX

#include <zephyr/kernel.h>
#include <zephyr/irq.h>
#include <zephyr/net/net_pkt.h>
#include <zephyr/net/net_if.h>
#include <zephyr/logging/log.h>
#include <string.h>

LOG_MODULE_REGISTER(cx6_interrupt, CONFIG_ETH_CX6_DX_LOG_LEVEL);

/* ========================================================================= */
/*  Internal Constants                                                       */
/* ========================================================================= */

#ifndef CONFIG_ETH_CX6_DX_POLL_BUDGET
#define CONFIG_ETH_CX6_DX_POLL_BUDGET   32
#endif

#ifndef CONFIG_ETH_CX6_DX_RX_BUF_SIZE
#define CONFIG_ETH_CX6_DX_RX_BUF_SIZE   1600
#endif

/** ISR priority — static, non-shared. */
#define CX6_ISR_PRIORITY                0U

/** ISR flags — none (edge-triggered MSI-X). */
#define CX6_ISR_FLAGS                   0U

/* ========================================================================= */
/*  Static RX Bounce Buffer                                                  */
/* ========================================================================= */
/*
 * SAFETY RATIONALE: A single static buffer is used to receive frame data
 * from the CQ poll before copying into a Zephyr net_pkt.  This avoids
 * dynamic allocation in the bottom-half.  Thread-safety is guaranteed
 * because the bottom-half work item is serialised by the Zephyr system
 * work queue (only one instance runs at a time per device).
 */

static uint8_t rx_bounce_buf[CONFIG_ETH_CX6_DX_RX_BUF_SIZE];

/* ========================================================================= */
/*  cx6_isr — Top-Half ISR                                                   */
/* ========================================================================= */
/*
 * SAFETY RATIONALE: The ISR must be as short as possible.  It only schedules
 * the bottom-half work item.  No MMIO reads, no logging, no locks — these
 * are all deferred to thread context.
 */

void cx6_isr(const void *arg)
{
    /*
     * The arg pointer is set during irq_connect_dynamic() and points to
     * the cx6_dev instance.  The const qualifier on the parameter is
     * mandated by the Zephyr ISR signature; we cast it away safely
     * because k_work_submit() requires a mutable pointer to the work item.
     */
    struct cx6_dev *dev = (struct cx6_dev *)(uintptr_t)arg;

    (void)k_work_submit(&dev->irq_work);
}

/* ========================================================================= */
/*  cx6_irq_work_handler — Bottom-Half Deferred Handler                      */
/* ========================================================================= */

void cx6_irq_work_handler(struct k_work *work)
{
    struct cx6_dev *dev  = NULL;
    int32_t         ret  = 0;
    uint16_t        rx_len = 0U;
    int32_t         budget = (int32_t)CONFIG_ETH_CX6_DX_POLL_BUDGET;
    int32_t         rx_count = 0;

    /*
     * SAFETY RATIONALE: container_of is the standard Zephyr pattern for
     * recovering the enclosing structure from a k_work pointer.  The offset
     * is computed at compile time.
     */
    dev = CONTAINER_OF(work, struct cx6_dev, irq_work);

    if (!cx6_state_at_least(dev, CX6_STATE_RUNNING)) {
        goto out;
    }

    /* ---- Step 1: Poll Event Queue ---- */
    ret = cx6_eq_poll(dev);
    if (ret < 0) {
        LOG_WRN("EQ poll error: %d", ret);
    }

    /* ---- Step 2: Poll TX Completion Queue ---- */
    ret = cx6_cq_poll_tx(dev);
    if (ret < 0) {
        LOG_WRN("TX CQ poll error: %d", ret);
    }

    /* ---- Step 3: Poll RX Completion Queue (bounded by budget) ---- */
    while (rx_count < budget) {
        struct net_pkt *pkt = NULL;

        rx_len = 0U;
        ret = cx6_cq_poll_rx(dev, rx_bounce_buf,
                             (uint16_t)CONFIG_ETH_CX6_DX_RX_BUF_SIZE,
                             &rx_len);
        if (ret == -EAGAIN) {
            /* No more CQEs available — exit the polling loop. */
            break;
        }
        if (ret != 0) {
            LOG_WRN("RX CQ poll error: %d", ret);
            break;
        }
        if (rx_len == 0U) {
            break;
        }

        /* Allocate a Zephyr net_pkt and copy the received frame. */
        pkt = net_pkt_rx_alloc_with_buffer(dev->iface, (size_t)rx_len,
                                           AF_UNSPEC, 0, K_NO_WAIT);
        if (pkt == NULL) {
            LOG_WRN("net_pkt alloc failed for %u byte frame", (uint32_t)rx_len);
            rx_count++;
            continue;
        }

        ret = net_pkt_write(pkt, rx_bounce_buf, (size_t)rx_len);
        if (ret != 0) {
            LOG_WRN("net_pkt_write failed: %d", ret);
            net_pkt_unref(pkt);
            rx_count++;
            continue;
        }

        ret = net_recv_data(dev->iface, pkt);
        if (ret != 0) {
            LOG_WRN("net_recv_data failed: %d", ret);
            net_pkt_unref(pkt);
        }

        rx_count++;
    }

    /* ---- Step 4: Repost RX buffers ---- */
    ret = cx6_rq_post_buffers(dev);
    if (ret < 0) {
        LOG_WRN("RX buffer repost error: %d", ret);
    }

    /* ---- Step 5: Rearm CQ/EQ doorbells ---- */
    /*
     * SAFETY RATIONALE: Writing the CQ and EQ doorbell registers re-enables
     * interrupt generation for subsequent completions/events.  The doorbell
     * value is the current consumer index stored in ring_meta.cons.
     */
    cx6_mmio_write32(dev->mmio.uar_vaddr,
                     dev->rx_cq.uar_db_off,
                     (uint32_t)dev->rx_cq.meta.cons);

    cx6_mmio_write32(dev->mmio.uar_vaddr,
                     dev->tx_cq.uar_db_off,
                     (uint32_t)dev->tx_cq.meta.cons);

    cx6_mmio_write32(dev->mmio.uar_vaddr,
                     CX6_UAR_CQ_DOORBELL,
                     (uint32_t)dev->eq.meta.cons);

out:
    return;
}

/* ========================================================================= */
/*  cx6_interrupt_init                                                       */
/* ========================================================================= */

int32_t cx6_interrupt_init(struct cx6_dev *dev)
{
    int32_t ret   = 0;
    int32_t irq_n = 0;

    if (dev == NULL) {
        ret = -EINVAL;
        goto out;
    }

    /* Initialise the deferred-work item */
    k_work_init(&dev->irq_work, cx6_irq_work_handler);

    /*
     * Connect the ISR to the MSI-X vector allocated during PCIe init.
     * irq_connect_dynamic() is the Zephyr API for run-time ISR registration.
     *
     * SAFETY RATIONALE: The IRQ number was obtained from the PCIe MSI-X
     * allocation in cx6_pcie_setup_msix().  It is stored in dev->eq.irq_num.
     */
    irq_n = (int32_t)dev->eq.irq_num;

    irq_connect_dynamic((unsigned int)irq_n,
                        CX6_ISR_PRIORITY,
                        cx6_isr,
                        dev,
                        CX6_ISR_FLAGS);

    irq_enable((unsigned int)irq_n);

    LOG_INF("Interrupt init complete — IRQ %u", (uint32_t)irq_n);

out:
    return ret;
}

/* ========================================================================= */
/*  cx6_interrupt_deinit                                                     */
/* ========================================================================= */

void cx6_interrupt_deinit(struct cx6_dev *dev)
{
    if (dev == NULL) {
        goto out;
    }

    /* Disable the IRQ line to prevent further ISR invocations */
    if (dev->eq.irq_num != 0U) {
        irq_disable((unsigned int)dev->eq.irq_num);
        LOG_DBG("IRQ %u disabled", dev->eq.irq_num);
    }

    /*
     * Cancel any pending deferred-work item and wait for any in-progress
     * handler to complete.
     *
     * SAFETY RATIONALE: k_work_cancel_sync() blocks until the work item
     * is guaranteed idle, preventing use-after-teardown of queue memory.
     */
    {
        struct k_work_sync sync;

        (void)k_work_cancel_sync(&dev->irq_work, &sync);
    }

    LOG_INF("Interrupt deinit complete");

out:
    return;
}

#else /* !CONFIG_ETH_CX6_DX — stub implementations for host testing */

#ifndef ENOTSUP
#define ENOTSUP 95
#endif

int32_t cx6_interrupt_init(struct cx6_dev *dev)
{
    (void)dev;
    return -ENOTSUP;
}

void cx6_interrupt_deinit(struct cx6_dev *dev)
{
    (void)dev;
}

void cx6_isr(const void *arg)
{
    (void)arg;
}

void cx6_irq_work_handler(struct k_work *work)
{
    (void)work;
}

#endif /* CONFIG_ETH_CX6_DX */
