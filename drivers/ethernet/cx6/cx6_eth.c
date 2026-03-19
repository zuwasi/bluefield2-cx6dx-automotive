/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * cx6_eth.c — ConnectX-6 Dx Zephyr Ethernet driver implementation: device
 *             lifecycle, transmit path, and network interface integration.
 *
 * Clean-room implementation derived from public hardware documentation.
 * NOT a Linux port — only hardware knowledge is used.
 *
 * MISRA C:2023 compliant: no bitfields for hardware access, fixed-width types,
 * no dynamic allocation, no recursion.  Single return point per function
 * (goto-cleanup pattern where needed).
 */

#include "cx6_eth.h"
#include "cx6_priv.h"
#include "cx6_regs.h"
#include "cx6_pcie.h"
#include "cx6_device.h"
#include "cx6_queue.h"
#include "cx6_interrupt.h"

#ifdef CONFIG_ETH_CX6_DX

#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/net/net_pkt.h>
#include <zephyr/net/net_if.h>
#include <zephyr/net/ethernet.h>
#include <zephyr/logging/log.h>
#include <string.h>

LOG_MODULE_REGISTER(cx6_eth, CONFIG_ETH_CX6_DX_LOG_LEVEL);

/* ========================================================================= */
/*  Internal Constants                                                       */
/* ========================================================================= */

/** Maximum Ethernet frame size: 1514 (header+payload) + 4 (FCS margin). */
#define CX6_ETH_MAX_FRAME_SIZE          UINT16_C(1518)

/** Standard Ethernet MTU. */
#define CX6_ETH_MTU                     UINT16_C(1500)

/** MAC address length in bytes. */
#define CX6_MAC_LEN                     UINT32_C(6)

/* ========================================================================= */
/*  Static Device Instance                                                   */
/* ========================================================================= */
/*
 * SAFETY RATIONALE: No dynamic allocation.  A single static device context
 * is used for the one supported NIC instance.  Zero-initialised at startup,
 * which sets state to CX6_STATE_RESET.
 */

static struct cx6_dev cx6_dev_instance;

/* ========================================================================= */
/*  Static TX Linearisation Buffer                                           */
/* ========================================================================= */
/*
 * SAFETY RATIONALE: net_pkt fragments are linearised into this buffer before
 * posting to the SQ.  Thread-safety relies on Zephyr's guarantee that the
 * Ethernet L2 send path is serialised per-interface.
 */

static uint8_t tx_linear_buf[CX6_ETH_MAX_FRAME_SIZE];

/* ========================================================================= */
/*  cx6_eth_send                                                             */
/* ========================================================================= */

int32_t cx6_eth_send(const struct device *dev, struct net_pkt *pkt)
{
    int32_t         ret       = 0;
    struct cx6_dev *cxdev     = NULL;
    uint16_t        frame_len = 0U;
    int32_t         read_ret  = 0;

    if ((dev == NULL) || (pkt == NULL)) {
        ret = -EINVAL;
        goto out;
    }

    cxdev = (struct cx6_dev *)dev->data;
    if (cxdev == NULL) {
        ret = -EINVAL;
        goto out;
    }

    if (!cx6_state_at_least(cxdev, CX6_STATE_RUNNING)) {
        LOG_WRN("Send rejected — device not in RUNNING state");
        ret = -ENETDOWN;
        goto out;
    }

    /* Linearise the net_pkt fragments into a contiguous buffer. */
    frame_len = (uint16_t)net_pkt_get_len(pkt);
    if (frame_len > CX6_ETH_MAX_FRAME_SIZE) {
        LOG_WRN("Frame too large: %u bytes (max %u)",
                (uint32_t)frame_len, (uint32_t)CX6_ETH_MAX_FRAME_SIZE);
        ret = -EMSGSIZE;
        goto out;
    }
    if (frame_len == 0U) {
        ret = -EINVAL;
        goto out;
    }

    read_ret = net_pkt_read(pkt, tx_linear_buf, (size_t)frame_len);
    if (read_ret != 0) {
        LOG_ERR("net_pkt_read failed: %d", read_ret);
        ret = -EIO;
        goto out;
    }

    /* Post the linearised frame to the send queue. */
    ret = cx6_sq_post_tx(cxdev, tx_linear_buf, frame_len);
    if (ret != 0) {
        if (ret == -ENOSPC) {
            LOG_WRN("TX ring full — dropping frame");
            ret = -ENOBUFS;
        }
        goto out;
    }

    /*
     * On success the driver owns the packet data (already copied into the
     * DMA buffer via cx6_sq_post_tx).  Release the net_pkt.
     */
    net_pkt_unref(pkt);

out:
    return ret;
}

/* ========================================================================= */
/*  cx6_eth_iface_init                                                       */
/* ========================================================================= */

void cx6_eth_iface_init(struct net_if *iface)
{
    const struct device *dev  = NULL;
    struct cx6_dev      *cxdev = NULL;

    if (iface == NULL) {
        goto out;
    }

    dev = net_if_get_device(iface);
    if (dev == NULL) {
        goto out;
    }

    cxdev = (struct cx6_dev *)dev->data;
    if (cxdev == NULL) {
        goto out;
    }

    /* Store the interface back-pointer for use in RX path. */
    cxdev->iface = iface;

    /* Bind the hardware MAC address to the interface. */
    net_if_set_link_addr(iface, cxdev->mac, CX6_MAC_LEN, NET_LINK_ETHERNET);

    /* Set the standard Ethernet MTU. */
    net_if_set_mtu(iface, (uint16_t)CX6_ETH_MTU);

    /* Report initial carrier state. */
    if (cxdev->link_up) {
        net_if_carrier_on(iface);
    } else {
        net_if_carrier_off(iface);
    }

    LOG_INF("Interface init: MAC=%02x:%02x:%02x:%02x:%02x:%02x link=%s",
            cxdev->mac[0], cxdev->mac[1], cxdev->mac[2],
            cxdev->mac[3], cxdev->mac[4], cxdev->mac[5],
            cxdev->link_up ? "up" : "down");

out:
    return;
}

/* ========================================================================= */
/*  cx6_eth_get_capabilities                                                 */
/* ========================================================================= */
/*
 * SAFETY RATIONALE: MVP returns no hardware-offload capabilities.
 * Capabilities can be added incrementally once validated.
 */

static enum ethernet_hw_caps cx6_eth_get_capabilities(const struct device *dev)
{
    (void)dev;
    return (enum ethernet_hw_caps)0;
}

/* ========================================================================= */
/*  cx6_eth_dev_init                                                         */
/* ========================================================================= */
/*
 * SAFETY RATIONALE: Initialisation follows a strict ordering enforced by
 * the state machine.  On any failure, teardown proceeds in reverse order
 * to release only those resources that were successfully acquired.
 */

int32_t cx6_eth_dev_init(const struct device *dev)
{
    int32_t         ret   = 0;
    struct cx6_dev *cxdev = &cx6_dev_instance;

    if (dev == NULL) {
        ret = -EINVAL;
        goto out;
    }

    /* Zero the device context to ensure a clean starting state. */
    (void)memset(cxdev, 0, sizeof(*cxdev));
    cxdev->zdev  = dev;
    cxdev->state = CX6_STATE_RESET;

    /*
     * Store the device data pointer so that Zephyr API callbacks can
     * recover the cx6_dev context from the struct device.
     *
     * NOTE: dev->data is declared const by ETH_NET_DEVICE_INIT; the cast
     * is required because the macro sets the pointer at compile time but
     * we also need to assign it here for the Zephyr net stack callbacks.
     */
    ((struct device *)dev)->data = cxdev;

    /* ---- Step 1: PCIe initialisation ---- */
    ret = cx6_pcie_init(cxdev);
    if (ret != 0) {
        LOG_ERR("PCIe init failed: %d", ret);
        goto err_pcie;
    }

    /* ---- Step 2: Firmware / command interface bring-up ---- */
    ret = cx6_device_init(cxdev);
    if (ret != 0) {
        LOG_ERR("Device init failed: %d", ret);
        goto err_device;
    }

    /* ---- Step 3: Data-path queue creation ---- */
    ret = cx6_queue_init(cxdev);
    if (ret != 0) {
        LOG_ERR("Queue init failed: %d", ret);
        goto err_queue;
    }

    /* ---- Step 4: Interrupt setup ---- */
    ret = cx6_interrupt_init(cxdev);
    if (ret != 0) {
        LOG_ERR("Interrupt init failed: %d", ret);
        goto err_interrupt;
    }

    /* ---- All subsystems up ---- */
    cxdev->state = CX6_STATE_RUNNING;
    LOG_INF("ConnectX-6 Dx driver initialised — state=RUNNING");
    goto out;

    /*
     * Reverse-order teardown on failure.
     * Each label falls through to tear down everything below it.
     */
err_interrupt:
    cx6_queue_deinit(cxdev);
err_queue:
    cx6_device_deinit(cxdev);
err_device:
    cx6_pcie_deinit(cxdev);
err_pcie:
    cxdev->state = CX6_STATE_ERROR;

out:
    return ret;
}

/* ========================================================================= */
/*  Ethernet API and Zephyr Device Registration                              */
/* ========================================================================= */

static const struct ethernet_api cx6_eth_api = {
    .iface_api.init    = cx6_eth_iface_init,
    .send              = cx6_eth_send,
    .get_capabilities  = cx6_eth_get_capabilities,
};

/*
 * SAFETY RATIONALE: ETH_NET_DEVICE_INIT is the standard Zephyr macro for
 * registering an Ethernet device.  It creates the device, the network
 * interface, and the L2 glue at link time — no dynamic allocation.
 */
ETH_NET_DEVICE_INIT(cx6_eth,
                    "ETH_CX6",
                    cx6_eth_dev_init,
                    NULL,                       /* pm_device (unused) */
                    &cx6_dev_instance,           /* device data */
                    NULL,                       /* config (unused) */
                    CONFIG_ETH_INIT_PRIORITY,
                    &cx6_eth_api,
                    NET_ETH_MTU);

#endif /* CONFIG_ETH_CX6_DX */
