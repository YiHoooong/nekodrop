// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#include <stddef.h>
#include <stdint.h>

#ifdef _WIN32
#ifdef MTKRADIO_CORE_EXPORTS
#define MTK_API __declspec(dllexport)
#else
#define MTK_API __declspec(dllimport)
#endif
#else
#define MTK_API __attribute__((visibility("default")))
#endif

#ifdef __cplusplus
extern "C" {
#endif

typedef struct MtkHandle MtkHandle;

typedef void (*MtkRxCallback)(const uint8_t *frame, size_t len, int8_t rssi, void *ctx);
typedef void (*MtkLogCallback)(const char *msg, void *ctx);

/* Rate modes for mtk_transmit(). */
enum {
  MTK_RATE_LEGACY = 0, /* rate_val = Mbps (6..54) */
  MTK_RATE_HT     = 1, /* rate_val = HT MCS (0..15) */
  MTK_RATE_VHT    = 2, /* rate_val = VHT MCS (0..9), nss = 1..2 */
};

/* Opens MT7922/MT7921 via winawdl_regproxy, boots firmware, sets own MAC and
 * channel/width, and optionally enables BSSID RX filtering (6 bytes, or NULL). */
MTK_API MtkHandle *mtk_open(const char *fw_dir, uint8_t channel, uint32_t width_mhz,
                            const uint8_t mac[6], const uint8_t *bssid_filter, int verbose,
                            MtkLogCallback log_cb, void *log_ctx, char *err_buf, size_t err_cap);

/* Enqueues a raw 802.11 frame (no radiotap header) onto the MT7922 TX DMA ring.
 * Pass kick=0 to batch multiple frames and follow with mtk_kick_tx().
 * Returns 1 on success, 0 if the TX ring is full or handle is invalid. */
MTK_API int mtk_transmit(MtkHandle *h, const uint8_t *frame, size_t len, uint8_t rate_mode,
                         uint8_t rate_val, uint8_t nss, uint8_t bw, uint8_t sgi, uint8_t no_ack,
                         uint8_t kick);

/* Rings the MT7922 TX DMA doorbell for any frames queued with kick=0. */
MTK_API void mtk_kick_tx(MtkHandle *h);

/* Polls RX DMA rings, invokes rx_cb for each matching 802.11 frame, and returns
 * the number of frames delivered to rx_cb. */
MTK_API size_t mtk_poll(MtkHandle *h, MtkRxCallback rx_cb, void *rx_ctx);

/* Switches operating channel and bandwidth (20/40/80 MHz). Returns 1 on success. */
MTK_API int mtk_set_channel(MtkHandle *h, uint8_t channel, uint32_t width_mhz);

/* Stops DMA, resets WF subsystem, and frees the handle. */
MTK_API void mtk_close(MtkHandle *h);

#ifdef __cplusplus
}
#endif
