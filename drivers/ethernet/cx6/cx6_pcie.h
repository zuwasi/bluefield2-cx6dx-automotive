/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * cx6_pcie.h — ConnectX-6 Dx PCIe bus interface: BAR mapping, bus mastering,
 *              MSI-X setup, and MMIO access wrappers.
 *
 * Clean-room implementation derived from public hardware documentation.
 * NOT a Linux port — only hardware knowledge is used.
 *
 * MISRA C:2023 compliant: no bitfields for hardware access, fixed-width types,
 * no dynamic allocation, no recursion.
 */

#ifndef CX6_PCIE_H
#define CX6_PCIE_H

#include <stdint.h>

/* Forward declare */
struct cx6_dev;

/* ========================================================================= */
/*  PCIe Lifecycle Functions                                                 */
/* ========================================================================= */

/**
 * cx6_pcie_init — Discover the ConnectX-6 Dx on the PCIe bus, enable bus
 * mastering, and map BARs. On success dev->state is set to CX6_STATE_PCIE_READY.
 *
 * @param dev  Pointer to the device context (must not be NULL).
 * @return     0 on success, negative errno on failure.
 */
int32_t cx6_pcie_init(struct cx6_dev *dev);

/**
 * cx6_pcie_deinit — Tear down MSI-X, unmap BARs, disable bus mastering, and
 * reset the PCIe-related device state.
 *
 * @param dev  Pointer to the device context (must not be NULL).
 */
void    cx6_pcie_deinit(struct cx6_dev *dev);

/**
 * cx6_pcie_map_bars — Map BAR0 into the CPU address space and store the
 * virtual address and size in dev->mmio.
 *
 * @param dev  Pointer to the device context.
 * @return     0 on success, negative errno on failure.
 */
int32_t cx6_pcie_map_bars(struct cx6_dev *dev);

/**
 * cx6_pcie_unmap_bars — Unmap all previously mapped BARs and clear the
 * mmio fields.
 *
 * @param dev  Pointer to the device context.
 */
void    cx6_pcie_unmap_bars(struct cx6_dev *dev);

/**
 * cx6_pcie_setup_msix — Allocate and enable the requested number of MSI-X
 * interrupt vectors.
 *
 * @param dev          Pointer to the device context.
 * @param num_vectors  Number of MSI-X vectors to allocate (must be >= 1).
 * @return             0 on success, negative errno on failure.
 */
int32_t cx6_pcie_setup_msix(struct cx6_dev *dev, uint32_t num_vectors);

/**
 * cx6_pcie_teardown_msix — Disable and release all MSI-X vectors previously
 * allocated by cx6_pcie_setup_msix().
 *
 * @param dev  Pointer to the device context.
 */
void    cx6_pcie_teardown_msix(struct cx6_dev *dev);

/* ========================================================================= */
/*  MMIO Access Wrappers                                                     */
/* ========================================================================= */
/*
 * SAFETY RATIONALE: All hardware register access goes through these wrappers
 * to ensure proper memory barriers and prevent compiler reordering. The
 * volatile pointer cast forces the compiler to emit the load/store, and the
 * inline assembly barrier prevents surrounding accesses from being moved
 * across the MMIO operation.
 */

/**
 * cx6_mmio_read32 — Read a 32-bit value from a memory-mapped register.
 *
 * @param base    Virtual base address of the MMIO region.
 * @param offset  Byte offset of the register within the region.
 * @return        The 32-bit value read from the register.
 */
static inline uint32_t cx6_mmio_read32(uintptr_t base, uint32_t offset)
{
    uintptr_t addr = base + (uintptr_t)offset;
    uint32_t  val  = *(volatile const uint32_t *)addr;

    __asm__ volatile("" ::: "memory");
    return val;
}

/**
 * cx6_mmio_write32 — Write a 32-bit value to a memory-mapped register.
 *
 * @param base    Virtual base address of the MMIO region.
 * @param offset  Byte offset of the register within the region.
 * @param value   The 32-bit value to write.
 */
static inline void cx6_mmio_write32(uintptr_t base, uint32_t offset,
                                    uint32_t value)
{
    uintptr_t addr = base + (uintptr_t)offset;

    __asm__ volatile("" ::: "memory");
    *(volatile uint32_t *)addr = value;
}

#endif /* CX6_PCIE_H */
