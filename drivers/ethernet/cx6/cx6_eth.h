/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * cx6_eth.h — ConnectX-6 Dx Zephyr Ethernet driver public interface:
 *             device init, send, and interface callbacks.
 *
 * Clean-room implementation derived from public hardware documentation.
 * NOT a Linux port — only hardware knowledge is used.
 *
 * MISRA C:2023 compliant: fixed-width types, no dynamic allocation,
 * no recursion.
 */

#ifndef CX6_ETH_H
#define CX6_ETH_H

#include <stdint.h>

struct cx6_dev;
struct net_pkt;
struct net_if;
struct device;

/**
 * cx6_eth_dev_init — Zephyr device initialisation entry point.
 *
 * Brings up PCIe, firmware command interface, queues, and interrupts.
 *
 * @param dev  Zephyr device instance.
 * @return     0 on success, negative errno on failure.
 */
int32_t cx6_eth_dev_init(const struct device *dev);

/**
 * cx6_eth_send — Transmit a network packet.
 *
 * @param dev  Zephyr device instance.
 * @param pkt  Network packet to transmit (consumed on success).
 * @return     0 on success, negative errno on failure.
 */
int32_t cx6_eth_send(const struct device *dev, struct net_pkt *pkt);

/**
 * cx6_eth_iface_init — Network interface initialisation callback.
 *
 * Binds the MAC address and sets initial carrier state.
 *
 * @param iface  Zephyr network interface.
 */
void    cx6_eth_iface_init(struct net_if *iface);

#endif /* CX6_ETH_H */
