/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * cx6_interrupt.h — ConnectX-6 Dx interrupt handling: ISR, deferred work,
 *                   and IRQ lifecycle management.
 *
 * Clean-room implementation derived from public hardware documentation.
 * NOT a Linux port — only hardware knowledge is used.
 *
 * MISRA C:2023 compliant: fixed-width types, no dynamic allocation,
 * no recursion.
 */

#ifndef CX6_INTERRUPT_H
#define CX6_INTERRUPT_H

#include <stdint.h>

struct cx6_dev;
struct k_work;

/**
 * cx6_interrupt_init — Initialise deferred-work item, connect the ISR to
 * the MSI-X vector, and enable the IRQ line.
 *
 * @param dev  Pointer to the device context (must not be NULL).
 * @return     0 on success, negative errno on failure.
 *
 * SAFETY RATIONALE: Must be called after cx6_queue_init() so that the EQ
 * and CQ rings are ready before interrupts can fire.
 */
int32_t cx6_interrupt_init(struct cx6_dev *dev);

/**
 * cx6_interrupt_deinit — Disable the IRQ, cancel pending deferred work,
 * and flush the work queue.
 *
 * @param dev  Pointer to the device context (must not be NULL).
 *
 * SAFETY RATIONALE: Must be called before cx6_queue_deinit() to ensure no
 * deferred handler can touch freed queue memory.
 */
void    cx6_interrupt_deinit(struct cx6_dev *dev);

/**
 * cx6_isr — Top-half interrupt service routine.  Must be minimal: schedules
 * the bottom-half work item and returns immediately.
 *
 * @param arg  Opaque pointer to struct cx6_dev.
 */
void    cx6_isr(const void *arg);

/**
 * cx6_irq_work_handler — Bottom-half deferred handler executed in thread
 * context via Zephyr k_work.  Polls EQ, TX CQ, and RX CQ.
 *
 * @param work  Pointer to the k_work item embedded in struct cx6_dev.
 */
void    cx6_irq_work_handler(struct k_work *work);

#endif /* CX6_INTERRUPT_H */
