/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * cx6_device.h — ConnectX-6 Dx device lifecycle and command interface.
 *
 * Clean-room implementation derived from public hardware documentation.
 * NOT a Linux port — only hardware knowledge is used.
 *
 * MISRA C:2023 compliant: fixed-width types, no dynamic allocation,
 * no recursion.
 */

#ifndef CX6_DEVICE_H
#define CX6_DEVICE_H

#include <stdint.h>

struct cx6_dev;

/* Device lifecycle */
int32_t cx6_device_init(struct cx6_dev *dev);
void    cx6_device_deinit(struct cx6_dev *dev);

/* Command interface */
int32_t cx6_cmd_exec(struct cx6_dev *dev, uint16_t opcode, uint16_t op_mod,
                     const uint8_t *in_buf, uint32_t in_len,
                     uint8_t *out_buf, uint32_t out_len);

/* HCA lifecycle commands */
int32_t cx6_device_enable_hca(struct cx6_dev *dev);
int32_t cx6_device_disable_hca(struct cx6_dev *dev);
int32_t cx6_device_set_issi(struct cx6_dev *dev);
int32_t cx6_device_query_pages(struct cx6_dev *dev, uint16_t op_mod, int32_t *num_pages);
int32_t cx6_device_give_pages(struct cx6_dev *dev, int32_t num_pages);
int32_t cx6_device_set_hca_cap(struct cx6_dev *dev);
int32_t cx6_device_init_hca(struct cx6_dev *dev);
int32_t cx6_device_teardown_hca(struct cx6_dev *dev);

/* Resource allocation */
int32_t cx6_device_alloc_pd(struct cx6_dev *dev);
int32_t cx6_device_dealloc_pd(struct cx6_dev *dev);
int32_t cx6_device_alloc_uar(struct cx6_dev *dev);
int32_t cx6_device_dealloc_uar(struct cx6_dev *dev);
int32_t cx6_device_alloc_td(struct cx6_dev *dev);

/* Query */
int32_t cx6_device_query_mac(struct cx6_dev *dev, uint8_t mac[6]);

#endif /* CX6_DEVICE_H */
