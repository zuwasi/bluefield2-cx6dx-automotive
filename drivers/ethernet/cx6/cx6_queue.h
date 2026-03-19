/**
 * @file cx6_queue.h
 * @brief ConnectX-6 Dx Queue Management Interface
 *
 * Public API for send queue (SQ), receive queue (RQ), completion queue (CQ),
 * and event queue (EQ) lifecycle and data-path operations.
 *
 * MISRA C:2023 compliant — fixed-width types, no dynamic allocation,
 * no recursion.
 *
 * SPDX-License-Identifier: Apache-2.0
 * Copyright (c) 2026 Zuwasi Ltd.
 */

#ifndef CX6_QUEUE_H
#define CX6_QUEUE_H

#include <stdint.h>

/* MISRA C:2023 Rule 20.3 — only standard headers above this point. */

struct cx6_dev; /* Forward declaration — full definition in cx6_priv.h */

/*--------------------------------------------------------------------------
 * Queue lifecycle
 *------------------------------------------------------------------------*/

/**
 * @brief Initialise all data-path queues (EQ, CQs, SQ, RQ).
 *
 * @param dev  Pointer to the device context (must not be NULL).
 * @return 0 on success, negative errno on failure.
 *
 * SAFETY RATIONALE: All ring memory is statically allocated and page-aligned
 * so no dynamic allocation occurs at run-time.
 */
int32_t cx6_queue_init(struct cx6_dev *dev);

/**
 * @brief Tear down all data-path queues and release HW resources.
 *
 * @param dev  Pointer to the device context (must not be NULL).
 */
void cx6_queue_deinit(struct cx6_dev *dev);

/*--------------------------------------------------------------------------
 * TX operations
 *------------------------------------------------------------------------*/

/**
 * @brief Post a single transmit frame on the send queue.
 *
 * @param dev   Pointer to the device context.
 * @param data  Pointer to the frame payload.
 * @param len   Payload length in bytes (must be <= CONFIG_ETH_CX6_DX_TX_BUF_SIZE).
 * @return 0 on success, -EINVAL on bad length, -ENOSPC if SQ is full.
 */
int32_t cx6_sq_post_tx(struct cx6_dev *dev, const uint8_t *data, uint16_t len);

/**
 * @brief Poll the TX completion queue and reclaim completed WQE slots.
 *
 * @param dev  Pointer to the device context.
 * @return Number of completions processed (>= 0), negative errno on error.
 */
int32_t cx6_cq_poll_tx(struct cx6_dev *dev);

/*--------------------------------------------------------------------------
 * RX operations
 *------------------------------------------------------------------------*/

/**
 * @brief Post (or re-post) receive buffers on the receive queue.
 *
 * @param dev  Pointer to the device context.
 * @return Number of buffers posted (>= 0), negative errno on error.
 */
int32_t cx6_rq_post_buffers(struct cx6_dev *dev);

/**
 * @brief Poll the RX completion queue for a single received frame.
 *
 * @param dev       Pointer to the device context.
 * @param buf       Destination buffer for the received frame.
 * @param buf_size  Size of @p buf in bytes.
 * @param rx_len    [out] Actual received frame length.
 * @return 0 on success, -EAGAIN if no CQE available, -ENOSPC if frame
 *         exceeds @p buf_size.
 */
int32_t cx6_cq_poll_rx(struct cx6_dev *dev, uint8_t *buf, uint16_t buf_size,
                        uint16_t *rx_len);

/*--------------------------------------------------------------------------
 * EQ operations
 *------------------------------------------------------------------------*/

/**
 * @brief Poll the event queue and dispatch events.
 *
 * @param dev  Pointer to the device context.
 * @return Number of events processed (>= 0), negative errno on error.
 */
int32_t cx6_eq_poll(struct cx6_dev *dev);

#endif /* CX6_QUEUE_H */
