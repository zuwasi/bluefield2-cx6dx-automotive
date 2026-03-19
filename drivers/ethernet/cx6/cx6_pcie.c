/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * cx6_pcie.c — ConnectX-6 Dx PCIe bus interface implementation: device
 *              discovery, BAR mapping, bus mastering, and MSI-X setup.
 *
 * Clean-room implementation derived from public hardware documentation.
 * NOT a Linux port — only hardware knowledge is used.
 *
 * MISRA C:2023 compliant: no bitfields for hardware access, fixed-width types,
 * no dynamic allocation, no recursion. Single return point per function
 * (goto-cleanup pattern where needed).
 */

#include "cx6_pcie.h"
#include "cx6_priv.h"
#include "cx6_regs.h"

#ifdef CONFIG_PCIE

#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/drivers/pcie/pcie.h>
#include <zephyr/logging/log.h>
#include <string.h>

LOG_MODULE_REGISTER(cx6_pcie, CONFIG_ETH_CX6_DX_LOG_LEVEL);

/* ========================================================================= */
/*  Internal Constants                                                       */
/* ========================================================================= */

/** Minimum BAR0 size to contain the initialization segment (8 KiB). */
#define CX6_BAR0_MIN_SIZE               UINT32_C(0x2000)

/** Maximum MSI-X vectors this driver will request. */
#define CX6_MSIX_MAX_VECTORS            UINT32_C(4)

/* ========================================================================= */
/*  cx6_pcie_map_bars                                                        */
/* ========================================================================= */

int32_t cx6_pcie_map_bars(struct cx6_dev *dev)
{
    int32_t   ret       = 0;
    uintptr_t bar0_addr = (uintptr_t)0;
    uint32_t  bar0_size = 0U;

    if (dev == NULL) {
        ret = -EINVAL;
        goto out;
    }

    /* Obtain BAR0 physical address from PCIe configuration space */
    bar0_addr = (uintptr_t)pcie_get_mbar(dev->pcie_bdf, 0U);
    if (bar0_addr == (uintptr_t)0) {
        LOG_ERR("BAR0 address is NULL for BDF 0x%08x",
                (uint32_t)dev->pcie_bdf);
        ret = -EIO;
        goto out;
    }

    /* Obtain BAR0 region size */
    bar0_size = (uint32_t)pcie_get_mbar_size(dev->pcie_bdf, 0U);
    if (bar0_size < CX6_BAR0_MIN_SIZE) {
        LOG_ERR("BAR0 size 0x%08x too small (minimum 0x%08x)",
                bar0_size, CX6_BAR0_MIN_SIZE);
        ret = -EIO;
        goto out;
    }

    /*
     * On Zephyr, PCIe MMIO regions are identity-mapped or pre-mapped by
     * the platform. The address returned by pcie_get_mbar() is directly
     * usable as a virtual address for MMIO access.
     */
    dev->mmio.bar0_vaddr = bar0_addr;
    dev->mmio.bar0_size  = bar0_size;

    LOG_INF("BAR0 mapped: vaddr=0x%08lx size=0x%08x",
            (unsigned long)dev->mmio.bar0_vaddr, dev->mmio.bar0_size);

out:
    return ret;
}

/* ========================================================================= */
/*  cx6_pcie_unmap_bars                                                      */
/* ========================================================================= */

void cx6_pcie_unmap_bars(struct cx6_dev *dev)
{
    if (dev == NULL) {
        goto out;
    }

    if (dev->mmio.bar0_vaddr != (uintptr_t)0) {
        /*
         * Zephyr does not require an explicit unmap for identity-mapped
         * PCIe MMIO regions. Clear the fields to prevent stale access.
         */
        LOG_DBG("Clearing BAR0 mapping: vaddr=0x%08lx",
                (unsigned long)dev->mmio.bar0_vaddr);

        dev->mmio.bar0_vaddr = (uintptr_t)0;
        dev->mmio.bar0_size  = 0U;
    }

out:
    return;
}

/* ========================================================================= */
/*  cx6_pcie_setup_msix                                                      */
/* ========================================================================= */

int32_t cx6_pcie_setup_msix(struct cx6_dev *dev, uint32_t num_vectors)
{
    int32_t  ret            = 0;
    uint32_t vectors_to_use = 0U;

    if (dev == NULL) {
        ret = -EINVAL;
        goto out;
    }

    if (num_vectors == 0U) {
        LOG_ERR("Requested 0 MSI-X vectors");
        ret = -EINVAL;
        goto out;
    }

    /* Clamp to driver maximum */
    if (num_vectors > CX6_MSIX_MAX_VECTORS) {
        vectors_to_use = CX6_MSIX_MAX_VECTORS;
    } else {
        vectors_to_use = num_vectors;
    }

    /*
     * Enable MSI-X via the Zephyr PCIe API. pcie_irq_enable() enables
     * interrupt delivery for the device. The actual ISR registration is
     * done separately when creating event queues.
     */
    if (pcie_irq_enable(dev->pcie_bdf, vectors_to_use) == false) {
        LOG_ERR("Failed to enable %u MSI-X vectors for BDF 0x%08x",
                vectors_to_use, (uint32_t)dev->pcie_bdf);
        ret = -EIO;
        goto out;
    }

    dev->eq.irq_num = vectors_to_use;

    LOG_INF("MSI-X enabled: %u vectors for BDF 0x%08x",
            vectors_to_use, (uint32_t)dev->pcie_bdf);

out:
    return ret;
}

/* ========================================================================= */
/*  cx6_pcie_teardown_msix                                                   */
/* ========================================================================= */

void cx6_pcie_teardown_msix(struct cx6_dev *dev)
{
    if (dev == NULL) {
        goto out;
    }

    if (dev->eq.irq_num != 0U) {
        LOG_DBG("Disabling MSI-X: %u vectors", dev->eq.irq_num);

        /*
         * Disable MSI-X interrupt delivery. On Zephyr, this is typically
         * handled by disabling individual IRQs; the PCIe layer does not
         * expose a bulk disable. We clear our tracking state here.
         */
        dev->eq.irq_num = 0U;
    }

out:
    return;
}

/* ========================================================================= */
/*  cx6_pcie_init                                                            */
/* ========================================================================= */

int32_t cx6_pcie_init(struct cx6_dev *dev)
{
    int32_t  ret      = 0;
    uint32_t pcie_id  = 0U;
    pcie_bdf_t bdf    = PCIE_BDF_NONE;

    if (dev == NULL) {
        ret = -EINVAL;
        goto out;
    }

    /* Build the expected PCIe ID from vendor and device */
    pcie_id = PCIE_ID(CX6_PCI_VENDOR_ID, CX6_PCI_DEVICE_ID_PF);

    /* Scan for the ConnectX-6 Dx device on the PCIe bus */
    bdf = pcie_bdf_lookup(pcie_id);
    if (bdf == PCIE_BDF_NONE) {
        LOG_ERR("ConnectX-6 Dx not found (vendor=0x%04x device=0x%04x)",
                (uint32_t)CX6_PCI_VENDOR_ID, (uint32_t)CX6_PCI_DEVICE_ID_PF);
        ret = -ENODEV;
        goto out;
    }

    LOG_INF("ConnectX-6 Dx found at BDF 0x%08x", (uint32_t)bdf);

    /* Store the BDF for use by BAR mapping and MSI-X setup */
    dev->pcie_bdf = bdf;

    /* Enable bus mastering so the NIC can perform DMA */
    pcie_set_cmd(bdf, PCIE_CONF_CMDSTAT_MASTER, true);
    LOG_DBG("Bus mastering enabled");

    /* Map BAR0 containing the initialization segment */
    ret = cx6_pcie_map_bars(dev);
    if (ret != 0) {
        LOG_ERR("BAR mapping failed: %d", ret);
        pcie_set_cmd(bdf, PCIE_CONF_CMDSTAT_MASTER, false);
        goto out;
    }

    /* PCIe layer is fully initialized */
    dev->state = CX6_STATE_PCIE_READY;
    LOG_INF("PCIe init complete — state=PCIE_READY");

out:
    return ret;
}

/* ========================================================================= */
/*  cx6_pcie_deinit                                                          */
/* ========================================================================= */

void cx6_pcie_deinit(struct cx6_dev *dev)
{
    if (dev == NULL) {
        goto out;
    }

    LOG_INF("PCIe deinit starting");

    /* Tear down MSI-X vectors */
    cx6_pcie_teardown_msix(dev);

    /* Unmap all BAR regions */
    cx6_pcie_unmap_bars(dev);

    /* Disable bus mastering to stop all DMA activity */
    if (dev->pcie_bdf != PCIE_BDF_NONE) {
        pcie_set_cmd(dev->pcie_bdf, PCIE_CONF_CMDSTAT_MASTER, false);
        LOG_DBG("Bus mastering disabled");
    }

    /* Reset device state */
    dev->state    = CX6_STATE_RESET;
    dev->pcie_bdf = PCIE_BDF_NONE;

    LOG_INF("PCIe deinit complete — state=RESET");

out:
    return;
}

#else /* !CONFIG_PCIE */

/*
 * Stub implementations when PCIe support is not enabled.
 * These allow the driver to compile for unit testing on hosts without
 * a Zephyr PCIe subsystem.
 */

#ifndef ENOTSUP
#define ENOTSUP 95
#endif
#ifndef EINVAL
#define EINVAL  22
#endif

int32_t cx6_pcie_init(struct cx6_dev *dev)
{
    (void)dev;
    return -ENOTSUP;
}

void cx6_pcie_deinit(struct cx6_dev *dev)
{
    (void)dev;
}

int32_t cx6_pcie_map_bars(struct cx6_dev *dev)
{
    (void)dev;
    return -ENOTSUP;
}

void cx6_pcie_unmap_bars(struct cx6_dev *dev)
{
    (void)dev;
}

int32_t cx6_pcie_setup_msix(struct cx6_dev *dev, uint32_t num_vectors)
{
    (void)dev;
    (void)num_vectors;
    return -ENOTSUP;
}

void cx6_pcie_teardown_msix(struct cx6_dev *dev)
{
    (void)dev;
}

#endif /* CONFIG_PCIE */
