/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * main.c — Minimal Zephyr application entry point for the ConnectX-6 Dx
 *          Ethernet driver. The driver registers itself via ETH_NET_DEVICE_INIT
 *          and requires no explicit initialisation from main().
 */

#include <zephyr/kernel.h>

int main(void)
{
	return 0;
}
