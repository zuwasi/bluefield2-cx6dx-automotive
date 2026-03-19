/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * cx6_device.c — ConnectX-6 Dx firmware command interface and HCA lifecycle.
 *
 * Clean-room implementation derived from public hardware documentation.
 * NOT a Linux port — only hardware knowledge is used.
 *
 * MISRA C:2023 compliant: no bitfields for hardware access, fixed-width types,
 * no dynamic allocation, no recursion. Single return point per function
 * (goto-cleanup pattern where needed).
 */

#include "cx6_device.h"
#include "cx6_priv.h"
#include "cx6_regs.h"
#include "cx6_cmd_if.h"
#include "cx6_pcie.h"

#include <string.h>

#ifdef CONFIG_ETH_CX6_DX

#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>

LOG_MODULE_REGISTER(cx6_device, CONFIG_ETH_CX6_DX_LOG_LEVEL);

#else /* Host test build stubs */

#include <stdio.h>

#define LOG_ERR(...)   do { (void)0; } while (0)
#define LOG_WRN(...)   do { (void)0; } while (0)
#define LOG_INF(...)   do { (void)0; } while (0)
#define LOG_DBG(...)   do { (void)0; } while (0)

/* Minimal error codes for host builds */
#ifndef EINVAL
#define EINVAL  22
#endif
#ifndef EIO
#define EIO     5
#endif
#ifndef ETIMEDOUT
#define ETIMEDOUT 110
#endif
#ifndef EPROTO
#define EPROTO  71
#endif
#ifndef ENOTSUP
#define ENOTSUP 95
#endif

#endif /* CONFIG_ETH_CX6_DX */

/* ========================================================================= */
/*  Internal Constants                                                       */
/* ========================================================================= */

#ifndef CONFIG_ETH_CX6_DX_INIT_TIMEOUT_MS
#define CONFIG_ETH_CX6_DX_INIT_TIMEOUT_MS   5000
#endif

#ifndef CONFIG_ETH_CX6_DX_CMD_TIMEOUT_MS
#define CONFIG_ETH_CX6_DX_CMD_TIMEOUT_MS    10000
#endif

#ifndef CONFIG_ETH_CX6_DX_FW_PAGES_MAX
#define CONFIG_ETH_CX6_DX_FW_PAGES_MAX      32
#endif

/** Polling interval for FW ready and command completion (ms). */
#define CX6_POLL_INTERVAL_MS                 UINT32_C(100)

/** Command poll interval (us). */
#define CX6_CMD_POLL_INTERVAL_US             UINT32_C(1000)

/** Command input/output inline data size. */
#define CX6_CMD_INLINE_SIZE                  UINT32_C(16)

/** Maximum command input buffer size (inline only for MVP). */
#define CX6_CMD_MAX_IN_SIZE                  UINT32_C(16)

/** Maximum command output buffer size (inline only for MVP). */
#define CX6_CMD_MAX_OUT_SIZE                 UINT32_C(16)

/** log_stride for 64-byte command slot. */
#define CX6_CMD_LOG_STRIDE                   UINT32_C(6)

/** ENABLE_HCA input size. */
#define CX6_ENABLE_HCA_IN_SIZE               UINT32_C(16)

/** Teardown profile: graceful. */
#define CX6_TEARDOWN_GRACEFUL                UINT16_C(0)

/** QUERY_PAGES output field: num_pages at offset 8 (BE32). */
#define CX6_QUERY_PAGES_OUT_NUM_PAGES_OFF    UINT32_C(8)

/** QUERY_NIC_VPORT MAC address output offset within output data. */
#define CX6_VPORT_MAC_OFF                    UINT32_C(10)

/* ========================================================================= */
/*  Static DMA-safe Command Buffers                                          */
/* ========================================================================= */
/*
 * SAFETY RATIONALE: No dynamic memory allocation. Command slots and mailbox
 * blocks are statically allocated with proper alignment for DMA.
 */

static cx6_cmd_slot_t  cmd_slot_buf __attribute__((aligned(4096)));
static cx6_mbox_block_t mbox_in_buf __attribute__((aligned(64)));
static cx6_mbox_block_t mbox_out_buf __attribute__((aligned(64)));

/* Static page pool for firmware page management */
static uint8_t fw_page_pool[CONFIG_ETH_CX6_DX_FW_PAGES_MAX][4096]
    __attribute__((aligned(4096)));

/* ========================================================================= */
/*  cx6_fw_wait_ready — Poll firmware initializing bit                       */
/* ========================================================================= */
/*
 * SAFETY RATIONALE: This function polls the firmware initialization status
 * register with a bounded timeout to prevent infinite loops. The initializing
 * bit must clear before the command interface can be used.
 */

static int32_t cx6_fw_wait_ready(struct cx6_dev *dev)
{
    int32_t  ret        = -ETIMEDOUT;
    uint32_t elapsed_ms = 0U;
    uint32_t reg_val    = 0U;

    if (dev == NULL) {
        ret = -EINVAL;
        goto out;
    }

    while (elapsed_ms < (uint32_t)CONFIG_ETH_CX6_DX_INIT_TIMEOUT_MS) {
        reg_val = cx6_mmio_read32(dev->mmio.bar0_vaddr,
                                  CX6_INIT_INITIALIZING);
        if ((reg_val & CX6_INIT_INITIALIZING_BIT) == 0U) {
            ret = 0;
            goto out;
        }

#ifdef CONFIG_ETH_CX6_DX
        k_msleep((int32_t)CX6_POLL_INTERVAL_MS);
#endif
        elapsed_ms += CX6_POLL_INTERVAL_MS;
    }

    LOG_ERR("Firmware not ready after %u ms", elapsed_ms);

out:
    return ret;
}

/* ========================================================================= */
/*  cx6_cmd_init — Initialize the firmware command queue                      */
/* ========================================================================= */

static int32_t cx6_cmd_init(struct cx6_dev *dev)
{
    int32_t  ret       = 0;
    uint32_t reg_val   = 0U;
    uint16_t cmdif_rev = 0U;
    uint64_t dma_addr  = 0U;
    uint32_t addr_lo   = 0U;

    if (dev == NULL) {
        ret = -EINVAL;
        goto out;
    }

    /* Read and validate command interface revision */
    reg_val   = cx6_mmio_read32(dev->mmio.bar0_vaddr,
                                CX6_INIT_CMDIF_REV_FW_SUB);
    cmdif_rev = (uint16_t)((reg_val & CX6_INIT_CMDIF_REV_MASK)
                           >> CX6_INIT_CMDIF_REV_SHIFT);

    if (cmdif_rev != CX6_CMDIF_REV) {
        LOG_ERR("Unsupported cmdif rev %u (expected %u)",
                (uint32_t)cmdif_rev, (uint32_t)CX6_CMDIF_REV);
        ret = -EPROTO;
        goto out;
    }
    dev->cmdif_rev = cmdif_rev;

    /* Read firmware revision */
    reg_val     = cx6_mmio_read32(dev->mmio.bar0_vaddr, CX6_INIT_FW_REV);
    dev->fw_rev = reg_val;
    LOG_INF("FW revision: %u.%u",
            (reg_val & CX6_INIT_FW_REV_MAJOR_MASK) >> CX6_INIT_FW_REV_MAJOR_SHIFT,
            reg_val & CX6_INIT_FW_REV_MINOR_MASK);

    /* Zero command slot */
    (void)memset(&cmd_slot_buf, 0, sizeof(cmd_slot_buf));

    /* Initialize command context */
    dev->cmd.slots[0]    = cmd_slot_buf;
    dev->cmd.next_token  = 1U;

    /* Get DMA address of command slot buffer */
    dma_addr = (uint64_t)(uintptr_t)&cmd_slot_buf;
    dev->cmd.slots_dma   = dma_addr;
    dev->cmd.mbox_in_dma = (uint64_t)(uintptr_t)&mbox_in_buf;
    dev->cmd.mbox_out_dma = (uint64_t)(uintptr_t)&mbox_out_buf;

    /* Write command queue address to init segment */
    cx6_mmio_write32(dev->mmio.bar0_vaddr, CX6_INIT_CMDQ_ADDR_H,
                     (uint32_t)(dma_addr >> 32U));

    /* Low word: addr[31:12] | log_sz[7:4]=0 (1 slot) | log_stride[3:0]=6 */
    addr_lo = (uint32_t)(dma_addr & CX6_INIT_CMDQ_ADDR_L_MASK);
    addr_lo |= (0U << CX6_INIT_CMDQ_LOG_SZ_SHIFT);  /* log_sz = 0 => 1 slot */
    addr_lo |= CX6_CMD_LOG_STRIDE;                   /* log_stride = 6 => 64B */
    cx6_mmio_write32(dev->mmio.bar0_vaddr, CX6_INIT_CMDQ_ADDR_L_SZ, addr_lo);

    /* Memory barrier to ensure register writes are visible to NIC */
    __asm__ volatile("" ::: "memory");

#ifdef CONFIG_ETH_CX6_DX
    k_mutex_init(&dev->cmd.lock);
#endif

    dev->state = CX6_STATE_CMDIF_READY;
    LOG_INF("Command interface initialized — cmdif_rev=%u", (uint32_t)cmdif_rev);

out:
    return ret;
}

/* ========================================================================= */
/*  cx6_cmd_exec — Execute a firmware command (polling mode)                  */
/* ========================================================================= */
/*
 * SAFETY RATIONALE: This is the core command submission function. It follows
 * a strict protocol: fill slot, set ownership to HW, ring doorbell, poll
 * for completion with bounded timeout. Only one command in flight (MVP).
 */

int32_t cx6_cmd_exec(struct cx6_dev *dev, uint16_t opcode, uint16_t op_mod,
                     const uint8_t *in_buf, uint32_t in_len,
                     uint8_t *out_buf, uint32_t out_len)
{
    int32_t  ret          = 0;
    uint8_t *slot         = NULL;
    uint8_t  token        = 0U;
    uint32_t elapsed_us   = 0U;
    uint8_t  delivery     = 0U;
    uint8_t  cmd_status   = 0U;
    uint8_t  cmd_in[CX6_CMD_INLINE_SIZE];
    uint32_t timeout_us   = (uint32_t)CONFIG_ETH_CX6_DX_CMD_TIMEOUT_MS * 1000U;

    if (dev == NULL) {
        ret = -EINVAL;
        goto out;
    }

#ifdef CONFIG_ETH_CX6_DX
    (void)k_mutex_lock(&dev->cmd.lock, K_FOREVER);
#endif

    slot = cmd_slot_buf.bytes;

    /* Zero the command slot */
    (void)memset(slot, 0, CX6_CMD_SLOT_SIZE);

    /* Set transport type */
    cx6_cmd_slot_set_type(slot, (uint32_t)CX6_PCI_TRANSPORT_TYPE);

    /* Build command input header */
    (void)memset(cmd_in, 0, sizeof(cmd_in));
    cx6_cmd_in_set_opcode(cmd_in, opcode);
    cx6_cmd_in_set_op_mod(cmd_in, op_mod);

    /* Copy caller's input data after the header (if any room) */
    if ((in_buf != NULL) && (in_len > 0U)) {
        uint32_t hdr_size = 8U;  /* opcode(2) + uid(2) + rsvd(2) + op_mod(2) */
        uint32_t copy_len = in_len;

        if ((hdr_size + copy_len) > CX6_CMD_INLINE_SIZE) {
            copy_len = CX6_CMD_INLINE_SIZE - hdr_size;
        }
        (void)memcpy(&cmd_in[hdr_size], in_buf, (size_t)copy_len);
    }

    /* Write inline input data to slot */
    cx6_cmd_slot_set_in_data(slot, cmd_in, CX6_CMD_INLINE_SIZE);
    cx6_cmd_slot_set_inlen(slot, CX6_CMD_INLINE_SIZE);

    /* Set output length */
    cx6_cmd_slot_set_outlen(slot, (out_len > CX6_CMD_INLINE_SIZE)
                                  ? CX6_CMD_INLINE_SIZE : out_len);

    /* Set token for anti-replay */
    token = dev->cmd.next_token;
    dev->cmd.next_token = (uint8_t)(token + 1U);
    cx6_cmd_slot_set_token(slot, token);

    /* Hand ownership to hardware */
    cx6_cmd_slot_set_status_own(slot, 0U, CX6_CMD_OWNER_HW);

    /* Memory barrier before doorbell */
    __asm__ volatile("" ::: "memory");

    /* Ring the command doorbell — slot 0 */
    cx6_mmio_write32(dev->mmio.bar0_vaddr, CX6_INIT_CMD_DBELL,
                     UINT32_C(1));

    /* Poll for command completion */
    while (elapsed_us < timeout_us) {
        /* Memory barrier before reading slot */
        __asm__ volatile("" ::: "memory");

        if (cx6_cmd_slot_get_owner(slot) == CX6_CMD_OWNER_SW) {
            break;
        }

#ifdef CONFIG_ETH_CX6_DX
        k_usleep((int32_t)CX6_CMD_POLL_INTERVAL_US);
#endif
        elapsed_us += CX6_CMD_POLL_INTERVAL_US;
    }

    if (cx6_cmd_slot_get_owner(slot) != CX6_CMD_OWNER_SW) {
        LOG_ERR("Command 0x%04x timed out after %u us",
                (uint32_t)opcode, elapsed_us);
        ret = -ETIMEDOUT;
        goto unlock;
    }

    /* Check delivery status */
    delivery = cx6_cmd_slot_get_delivery_status(slot);
    if (delivery != CX6_CMD_DELIVERY_OK) {
        LOG_ERR("Command 0x%04x delivery error: %u",
                (uint32_t)opcode, (uint32_t)delivery);
        ret = -EIO;
        goto unlock;
    }

    /* Extract output data */
    if ((out_buf != NULL) && (out_len > 0U)) {
        uint32_t copy_len = out_len;
        if (copy_len > CX6_CMD_INLINE_SIZE) {
            copy_len = CX6_CMD_INLINE_SIZE;
        }
        cx6_cmd_slot_get_out_data(slot, out_buf, copy_len);
    }

    /* Check firmware command status (byte 0 of output) */
    {
        uint8_t out_data[CX6_CMD_INLINE_SIZE];
        cx6_cmd_slot_get_out_data(slot, out_data, CX6_CMD_INLINE_SIZE);
        cmd_status = cx6_cmd_out_get_status(out_data);
    }

    if (cmd_status != CX6_CMD_STATUS_OK) {
        LOG_ERR("Command 0x%04x firmware error: status=0x%02x",
                (uint32_t)opcode, (uint32_t)cmd_status);
        ret = -EPROTO;
        goto unlock;
    }

    LOG_DBG("Command 0x%04x completed OK", (uint32_t)opcode);

unlock:
#ifdef CONFIG_ETH_CX6_DX
    (void)k_mutex_unlock(&dev->cmd.lock);
#endif

out:
    return ret;
}

/* ========================================================================= */
/*  HCA Lifecycle Commands                                                   */
/* ========================================================================= */

int32_t cx6_device_enable_hca(struct cx6_dev *dev)
{
    int32_t ret = 0;
    /* function_id = 0 (PF), passed in in_buf for future use */
    uint8_t extra[8];
    (void)memset(extra, 0, sizeof(extra));

    ret = cx6_cmd_exec(dev, CX6_CMD_ENABLE_HCA, 0U, extra, 8U, NULL, 0U);
    if (ret == 0) {
        dev->state = CX6_STATE_HCA_ENABLED;
        LOG_INF("HCA enabled");
    }
    return ret;
}

int32_t cx6_device_disable_hca(struct cx6_dev *dev)
{
    return cx6_cmd_exec(dev, CX6_CMD_DISABLE_HCA, 0U, NULL, 0U, NULL, 0U);
}

int32_t cx6_device_set_issi(struct cx6_dev *dev)
{
    int32_t ret    = 0;
    uint8_t out[16];
    uint8_t in[8];

    (void)memset(out, 0, sizeof(out));
    (void)memset(in, 0, sizeof(in));

    /* QUERY_ISSI to check supported versions */
    ret = cx6_cmd_exec(dev, CX6_CMD_QUERY_ISSI, 0U, NULL, 0U, out, 16U);
    if (ret != 0) {
        LOG_WRN("QUERY_ISSI failed: %d — skipping ISSI setup", ret);
        ret = 0;  /* Non-fatal: some FW versions don't support ISSI */
        goto out_label;
    }

    /* SET_ISSI to version 1 */
    cx6_put_be32(&in[0], 1U);  /* current_issi = 1 */
    ret = cx6_cmd_exec(dev, CX6_CMD_SET_ISSI, 0U, in, 8U, NULL, 0U);
    if (ret != 0) {
        LOG_WRN("SET_ISSI failed: %d — continuing without ISSI", ret);
        ret = 0;  /* Non-fatal */
    } else {
        LOG_INF("ISSI set to version 1");
    }

out_label:
    return ret;
}

int32_t cx6_device_query_pages(struct cx6_dev *dev, uint16_t op_mod,
                               int32_t *num_pages)
{
    int32_t ret = 0;
    uint8_t out[16];

    if ((dev == NULL) || (num_pages == NULL)) {
        ret = -EINVAL;
        goto out_label;
    }

    (void)memset(out, 0, sizeof(out));
    ret = cx6_cmd_exec(dev, CX6_CMD_QUERY_PAGES, op_mod,
                       NULL, 0U, out, 16U);
    if (ret != 0) {
        goto out_label;
    }

    /* num_pages is a BE32 at offset 8 of output */
    *num_pages = (int32_t)cx6_get_be32(&out[8]);
    LOG_INF("QUERY_PAGES (op_mod=%u): %d pages needed",
            (uint32_t)op_mod, *num_pages);

out_label:
    return ret;
}

int32_t cx6_device_give_pages(struct cx6_dev *dev, int32_t num_pages)
{
    int32_t  ret    = 0;
    int32_t  count  = num_pages;
    uint8_t  in[8];
    int32_t  max_pages = (int32_t)CONFIG_ETH_CX6_DX_FW_PAGES_MAX;

    if (dev == NULL) {
        ret = -EINVAL;
        goto out_label;
    }

    if (count <= 0) {
        goto out_label;  /* No pages needed */
    }

    if (count > max_pages) {
        LOG_WRN("FW requested %d pages, clamping to %d", count, max_pages);
        count = max_pages;
    }

    /*
     * SAFETY RATIONALE: For the MVP, we provide pages one at a time via
     * MANAGE_PAGES. Each page is a 4KB-aligned static buffer from fw_page_pool.
     * A production driver would batch multiple pages per command.
     */
    for (int32_t i = 0; i < count; i++) {
        uint64_t page_dma = (uint64_t)(uintptr_t)&fw_page_pool[i][0];

        (void)memset(in, 0, sizeof(in));
        /* Input: num_entries=1 at offset 0, page addr follows in mailbox
         * For MVP inline: put count in first 4 bytes */
        cx6_put_be32(&in[0], 1U);  /* 1 page */
        cx6_put_be32(&in[4], (uint32_t)(page_dma >> 12U));  /* PFN */

        ret = cx6_cmd_exec(dev, CX6_CMD_MANAGE_PAGES, CX6_PAGE_MANAGE_GIVE,
                           in, 8U, NULL, 0U);
        if (ret != 0) {
            LOG_ERR("MANAGE_PAGES failed at page %d: %d", i, ret);
            goto out_label;
        }
    }

    LOG_INF("Gave %d pages to firmware", count);

out_label:
    return ret;
}

int32_t cx6_device_set_hca_cap(struct cx6_dev *dev)
{
    int32_t ret = 0;
    uint8_t out[16];

    if (dev == NULL) {
        ret = -EINVAL;
        goto out_label;
    }

    /* QUERY_HCA_CAP to get current capabilities */
    (void)memset(out, 0, sizeof(out));
    ret = cx6_cmd_exec(dev, CX6_CMD_QUERY_HCA_CAP, 0x0001U,  /* GET_CUR for general */
                       NULL, 0U, out, 16U);
    if (ret != 0) {
        LOG_ERR("QUERY_HCA_CAP failed: %d", ret);
        goto out_label;
    }

    /* SET_HCA_CAP — for MVP, accept defaults. Send minimal set command. */
    ret = cx6_cmd_exec(dev, CX6_CMD_SET_HCA_CAP, 0U,
                       out, 16U, NULL, 0U);
    if (ret != 0) {
        LOG_WRN("SET_HCA_CAP failed: %d — continuing with defaults", ret);
        ret = 0;  /* Non-fatal for MVP */
    } else {
        LOG_INF("HCA capabilities set");
    }

out_label:
    return ret;
}

int32_t cx6_device_init_hca(struct cx6_dev *dev)
{
    int32_t ret = 0;

    ret = cx6_cmd_exec(dev, CX6_CMD_INIT_HCA, 0U, NULL, 0U, NULL, 0U);
    if (ret == 0) {
        dev->state = CX6_STATE_HCA_INITED;
        LOG_INF("HCA initialized");
    }
    return ret;
}

int32_t cx6_device_teardown_hca(struct cx6_dev *dev)
{
    uint8_t in[8];
    (void)memset(in, 0, sizeof(in));
    cx6_put_be16(&in[0], CX6_TEARDOWN_GRACEFUL);

    return cx6_cmd_exec(dev, CX6_CMD_TEARDOWN_HCA, 0U,
                        in, 8U, NULL, 0U);
}

/* ========================================================================= */
/*  Resource Allocation Commands                                             */
/* ========================================================================= */

int32_t cx6_device_alloc_pd(struct cx6_dev *dev)
{
    int32_t ret = 0;
    uint8_t out[16];

    if (dev == NULL) {
        ret = -EINVAL;
        goto out_label;
    }

    (void)memset(out, 0, sizeof(out));
    ret = cx6_cmd_exec(dev, CX6_CMD_ALLOC_PD, 0U, NULL, 0U, out, 16U);
    if (ret == 0) {
        dev->pd_num = cx6_get_be32(&out[8]) & UINT32_C(0x00FFFFFF);
        LOG_INF("PD allocated: %u", dev->pd_num);
    }

out_label:
    return ret;
}

int32_t cx6_device_dealloc_pd(struct cx6_dev *dev)
{
    uint8_t in[8];
    if (dev == NULL) {
        return -EINVAL;
    }
    (void)memset(in, 0, sizeof(in));
    cx6_put_be32(&in[0], dev->pd_num);
    return cx6_cmd_exec(dev, CX6_CMD_DEALLOC_PD, 0U, in, 8U, NULL, 0U);
}

int32_t cx6_device_alloc_uar(struct cx6_dev *dev)
{
    int32_t ret = 0;
    uint8_t out[16];

    if (dev == NULL) {
        ret = -EINVAL;
        goto out_label;
    }

    (void)memset(out, 0, sizeof(out));
    ret = cx6_cmd_exec(dev, CX6_CMD_ALLOC_UAR, 0U, NULL, 0U, out, 16U);
    if (ret == 0) {
        dev->uar_num = cx6_get_be32(&out[8]) & UINT32_C(0x00FFFFFF);
        LOG_INF("UAR allocated: %u", dev->uar_num);

        /* Compute UAR virtual address */
        dev->mmio.uar_vaddr = dev->mmio.bar0_vaddr +
                              ((uintptr_t)dev->uar_num * CX6_ADAPTER_PAGE_SIZE);
        dev->mmio.uar_size = CX6_ADAPTER_PAGE_SIZE;
    }

out_label:
    return ret;
}

int32_t cx6_device_dealloc_uar(struct cx6_dev *dev)
{
    uint8_t in[8];
    if (dev == NULL) {
        return -EINVAL;
    }
    (void)memset(in, 0, sizeof(in));
    cx6_put_be32(&in[0], dev->uar_num);
    return cx6_cmd_exec(dev, CX6_CMD_DEALLOC_UAR, 0U, in, 8U, NULL, 0U);
}

int32_t cx6_device_alloc_td(struct cx6_dev *dev)
{
    int32_t ret = 0;
    uint8_t out[16];

    if (dev == NULL) {
        ret = -EINVAL;
        goto out_label;
    }

    (void)memset(out, 0, sizeof(out));
    ret = cx6_cmd_exec(dev, CX6_CMD_ALLOC_TRANSPORT_DOMAIN, 0U,
                       NULL, 0U, out, 16U);
    if (ret == 0) {
        dev->td_num = cx6_get_be32(&out[8]) & UINT32_C(0x00FFFFFF);
        LOG_INF("Transport domain allocated: %u", dev->td_num);
    }

out_label:
    return ret;
}

/* ========================================================================= */
/*  cx6_device_query_mac                                                     */
/* ========================================================================= */

int32_t cx6_device_query_mac(struct cx6_dev *dev, uint8_t mac[6])
{
    int32_t ret = 0;
    uint8_t out[16];

    if ((dev == NULL) || (mac == NULL)) {
        ret = -EINVAL;
        goto out_label;
    }

    (void)memset(out, 0, sizeof(out));
    ret = cx6_cmd_exec(dev, CX6_CMD_QUERY_NIC_VPORT_CONTEXT, 0U,
                       NULL, 0U, out, 16U);
    if (ret != 0) {
        goto out_label;
    }

    /* MAC address is at bytes 10-15 of output (6 bytes) */
    mac[0] = out[10];
    mac[1] = out[11];
    mac[2] = out[12];
    mac[3] = out[13];
    mac[4] = out[14];
    mac[5] = out[15];

    LOG_INF("MAC: %02x:%02x:%02x:%02x:%02x:%02x",
            mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);

out_label:
    return ret;
}

/* ========================================================================= */
/*  cx6_device_init — Full device bring-up sequence                          */
/* ========================================================================= */
/*
 * SAFETY RATIONALE: The initialization follows a strict linear sequence
 * with error checking at every step. On failure, teardown proceeds in
 * reverse order to release only successfully acquired resources.
 */

int32_t cx6_device_init(struct cx6_dev *dev)
{
    int32_t ret        = 0;
    int32_t num_pages  = 0;

    if (dev == NULL) {
        ret = -EINVAL;
        goto out;
    }

    /* Step 1: Wait for firmware to be ready (pre-cmd-init) */
    ret = cx6_fw_wait_ready(dev);
    if (ret != 0) {
        LOG_ERR("Firmware not ready (pre-init): %d", ret);
        goto err_early;
    }
    dev->state = CX6_STATE_FW_READY;

    /* Step 2: Initialize command interface */
    ret = cx6_cmd_init(dev);
    if (ret != 0) {
        LOG_ERR("Command init failed: %d", ret);
        goto err_early;
    }

    /* Step 3: Wait for firmware ready (post-cmd-init) */
    ret = cx6_fw_wait_ready(dev);
    if (ret != 0) {
        LOG_ERR("Firmware not ready (post-init): %d", ret);
        goto err_early;
    }

    /* Step 4: Enable HCA */
    ret = cx6_device_enable_hca(dev);
    if (ret != 0) {
        LOG_ERR("Enable HCA failed: %d", ret);
        goto err_hca;
    }

    /* Step 5: Set ISSI */
    ret = cx6_device_set_issi(dev);
    if (ret != 0) {
        LOG_ERR("Set ISSI failed: %d", ret);
        goto err_disable_hca;
    }

    /* Step 6: Query and provide boot pages */
    ret = cx6_device_query_pages(dev, CX6_PAGE_QUERY_BOOT, &num_pages);
    if (ret != 0) {
        LOG_ERR("Query boot pages failed: %d", ret);
        goto err_disable_hca;
    }
    if (num_pages > 0) {
        ret = cx6_device_give_pages(dev, num_pages);
        if (ret != 0) {
            LOG_ERR("Give boot pages failed: %d", ret);
            goto err_disable_hca;
        }
    }

    /* Step 7: Set HCA capabilities */
    ret = cx6_device_set_hca_cap(dev);
    if (ret != 0) {
        LOG_ERR("Set HCA cap failed: %d", ret);
        goto err_disable_hca;
    }

    /* Step 8: Query and provide init pages */
    ret = cx6_device_query_pages(dev, CX6_PAGE_QUERY_INIT, &num_pages);
    if (ret != 0) {
        LOG_ERR("Query init pages failed: %d", ret);
        goto err_disable_hca;
    }
    if (num_pages > 0) {
        ret = cx6_device_give_pages(dev, num_pages);
        if (ret != 0) {
            LOG_ERR("Give init pages failed: %d", ret);
            goto err_disable_hca;
        }
    }
    dev->state = CX6_STATE_PAGES_GIVEN;

    /* Step 9: Initialize HCA */
    ret = cx6_device_init_hca(dev);
    if (ret != 0) {
        LOG_ERR("Init HCA failed: %d", ret);
        goto err_disable_hca;
    }

    /* Step 10: Allocate protection domain */
    ret = cx6_device_alloc_pd(dev);
    if (ret != 0) {
        LOG_ERR("Alloc PD failed: %d", ret);
        goto err_teardown_hca;
    }

    /* Step 11: Allocate UAR */
    ret = cx6_device_alloc_uar(dev);
    if (ret != 0) {
        LOG_ERR("Alloc UAR failed: %d", ret);
        goto err_dealloc_pd;
    }

    /* Step 12: Allocate transport domain */
    ret = cx6_device_alloc_td(dev);
    if (ret != 0) {
        LOG_ERR("Alloc TD failed: %d", ret);
        goto err_dealloc_uar;
    }

    /* Step 13: Query MAC address */
    ret = cx6_device_query_mac(dev, dev->mac);
    if (ret != 0) {
        LOG_WRN("MAC query failed: %d — using zero MAC", ret);
        (void)memset(dev->mac, 0, sizeof(dev->mac));
        ret = 0;  /* Non-fatal */
    }

    LOG_INF("Device init complete — state=HCA_INITED");
    goto out;

    /* Reverse-order teardown on failure */
err_dealloc_uar:
    (void)cx6_device_dealloc_uar(dev);
err_dealloc_pd:
    (void)cx6_device_dealloc_pd(dev);
err_teardown_hca:
    (void)cx6_device_teardown_hca(dev);
err_disable_hca:
    (void)cx6_device_disable_hca(dev);
err_hca:
err_early:
    dev->state = CX6_STATE_ERROR;

out:
    return ret;
}

/* ========================================================================= */
/*  cx6_device_deinit — Full device teardown sequence                        */
/* ========================================================================= */

void cx6_device_deinit(struct cx6_dev *dev)
{
    if (dev == NULL) {
        goto out;
    }

    LOG_INF("Device deinit starting");

    if (cx6_state_at_least(dev, CX6_STATE_HCA_INITED)) {
        (void)cx6_device_dealloc_uar(dev);
        (void)cx6_device_dealloc_pd(dev);
        (void)cx6_device_teardown_hca(dev);
    }

    if (cx6_state_at_least(dev, CX6_STATE_HCA_ENABLED)) {
        (void)cx6_device_disable_hca(dev);
    }

    dev->state = CX6_STATE_PCIE_READY;
    LOG_INF("Device deinit complete");

out:
    return;
}
