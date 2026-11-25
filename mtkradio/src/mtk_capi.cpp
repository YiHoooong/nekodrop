// SPDX-License-Identifier: GPL-2.0-only
#define MTKRADIO_CORE_EXPORTS
#include "mtk_capi.h"

#include <array>
#include <cstdio>
#include <cstring>
#include <new>
#include <string>

#include "mtk_dev.h"

struct MtkHandle {
  mtk::MtkDevice dev;
  bool filter_active = false;
  std::array<uint8_t, 6> bssid_filter{};

  explicit MtkHandle(mtk::MtkDevice::Logger logger) : dev(std::move(logger)) {}
};

static void copy_err(const std::string &err, char *buf, size_t cap) {
  if (!buf || cap == 0) return;
  const size_t n = (err.size() < cap - 1) ? err.size() : (cap - 1);
  if (n > 0) std::memcpy(buf, err.data(), n);
  buf[n] = '\0';
}

extern "C" {

MTK_API MtkHandle *mtk_open(const char *fw_dir, uint8_t channel, uint32_t width_mhz,
                            const uint8_t mac[6], const uint8_t *bssid_filter, int verbose,
                            MtkLogCallback log_cb, void *log_ctx, char *err_buf, size_t err_cap) {
  if (!mac) {
    copy_err("mac pointer is null", err_buf, err_cap);
    return nullptr;
  }
  mtk::MtkDevice::Logger logger;
  if (log_cb) {
    logger = [log_cb, log_ctx](const std::string &msg) { log_cb(msg.c_str(), log_ctx); };
  }
  auto *h = new (std::nothrow) MtkHandle(std::move(logger));
  if (!h) {
    copy_err("out of memory", err_buf, err_cap);
    return nullptr;
  }

  if (bssid_filter) {
    bool nonzero = false;
    for (int i = 0; i < 6; i++) {
      h->bssid_filter[i] = bssid_filter[i];
      if (bssid_filter[i] != 0) nonzero = true;
    }
    h->filter_active = nonzero;
  }

  mtk::MtkDevice::Options opts{};
  if (fw_dir && fw_dir[0] != '\0') opts.firmware_dir = fw_dir;
  opts.verbose = (verbose != 0);

  std::string err;
  if (!h->dev.open(opts, err)) {
    copy_err(err, err_buf, err_cap);
    delete h;
    return nullptr;
  }
  if (!h->dev.start_monitor(channel, width_mhz ? width_mhz : 80u, mac)) {
    copy_err("start_monitor failed (set_address / set_channel)", err_buf, err_cap);
    h->dev.close();
    delete h;
    return nullptr;
  }
  return h;
}

MTK_API int mtk_transmit(MtkHandle *h, const uint8_t *frame, size_t len, uint8_t rate_mode,
                         uint8_t rate_val, uint8_t nss, uint8_t bw, uint8_t sgi, uint8_t no_ack,
                         uint8_t kick) {
  if (!h || !frame || len < 16) return 0;
  mtk::TxParams p{};
  p.no_ack = (no_ack != 0);
  p.sgi = (sgi != 0);
  p.bw = bw;
  if (rate_mode == MTK_RATE_VHT) {
    p.is_vht = true;
    p.mcs = rate_val;
    p.nss = (nss >= 1 && nss <= 2) ? nss : 1;
  } else if (rate_mode == MTK_RATE_HT) {
    p.is_ht = true;
    p.mcs = rate_val;
  } else {
    p.rate_mbps = rate_val ? rate_val : 6u;
  }
  return h->dev.transmit(frame, len, p, kick != 0) ? 1 : 0;
}

MTK_API void mtk_kick_tx(MtkHandle *h) {
  if (h) h->dev.kick_tx();
}

MTK_API size_t mtk_poll(MtkHandle *h, MtkRxCallback rx_cb, void *rx_ctx) {
  if (!h) return 0;
  size_t delivered = 0;
  (void)h->dev.poll([&](const mtk::RxFrame &f) {
    if (h->filter_active && f.len >= 22 &&
        std::memcmp(f.data + 16, h->bssid_filter.data(), 6) != 0) {
      return;
    }
    if (rx_cb) {
      rx_cb(f.data, f.len, f.dbm, rx_ctx);
      delivered++;
    }
  });
  return delivered;
}

MTK_API int mtk_set_channel(MtkHandle *h, uint8_t channel, uint32_t width_mhz) {
  if (!h) return 0;
  return h->dev.set_channel(channel, width_mhz ? width_mhz : 80u) ? 1 : 0;
}

MTK_API void mtk_close(MtkHandle *h) {
  if (!h) return;
  h->dev.close();
  delete h;
}

} // extern "C"
