// SPDX-License-Identifier: GPL-2.0-only
/*
 * User-mode PCIe driver for MediaTek MT7922 / MT7921 (Connac2) on Windows,
 * built on nekodrop's UMDF register proxy (RegProxy) and 32-bit AWE DMA pool.
 *
 * Interrupt-free: polls WFDMA descriptor DDONE bits directly from user mode.
 */
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "mtk_dma.h"
#include "mtk_regs.h"
#include "../../iwxradio/src/proxy.h"

namespace mtk {

struct RxFrame {
  const uint8_t *data = nullptr; /* raw 802.11 frame, no FCS */
  size_t len = 0;
  int8_t dbm = -127;
  uint8_t channel = 0;
};

struct Ring {
  uint32_t reg_base = 0; /* BAR0 offset of desc_base */
  uint32_t count = 0;
  uint32_t head = 0;     /* next descriptor to submit (TX) or refill (RX) */
  uint32_t tail = 0;     /* next descriptor to reclaim (TX) or consume (RX) */
  DmaBuf desc_buf;       /* array of `count` MtkDesc */
  std::vector<DmaBuf> bufs; /* per-slot 4 KiB payload buffer */
  std::vector<DmaBuf> txwi; /* per-slot 64-byte TXD+TXP buffer (TX data only) */

  MtkDesc *descs() const { return reinterpret_cast<MtkDesc *>(desc_buf.va); }
};

class MtkDevice {
public:
  struct Options {
    std::string firmware_dir;
    bool verbose = false;
  };

  using Logger = std::function<void(const std::string &)>;
  using RxHandler = std::function<void(const RxFrame &)>;

  explicit MtkDevice(Logger log) : _log(std::move(log)) {}
  ~MtkDevice();

  /* Safe hardware probe: opens RegProxy, reads MT_HW_CHIPID/REV, tests driver-own. */
  bool probe(std::string &error);

  /* Hardware RGU whole-subsystem reset + release ownership (helps OEM mtkwlex rebind). */
  bool hard_reset(std::string &error);

  /* Full bring-up: probe + 32-bit DMA pool + WFDMA rings + firmware download + MAC init. */
  bool open(const Options &options, std::string &error);

  /* Starts raw 802.11 monitor/AWDL reception and hardware ACK for `address`. */
  bool start_monitor(uint8_t channel, unsigned width_mhz, const uint8_t address[6]);
  bool set_channel(uint8_t channel, unsigned width_mhz);
  bool set_address(const uint8_t address[6]);

  /* Injects a raw 802.11 frame (no FCS) at fixed OFDM rate (e.g. 6 or 24 Mbps). */
  bool transmit(const uint8_t *frame, size_t len, unsigned rate_mbps = 6);

  /* Polls RX data + MCU rings and invokes `on_rx` for each received 802.11 frame. */
  size_t poll(const RxHandler &on_rx);

  void close();

  uint32_t chip_id() const { return _chip_id; }
  uint32_t hw_rev() const { return _hw_rev; }
  uint8_t channel() const { return _channel; }
  unsigned width_mhz() const { return _width_mhz; }

  /* Low-level register helpers (exposed for diagnostics). */
  uint32_t rr(uint32_t addr);
  void wr(uint32_t addr, uint32_t val);
  void rmw(uint32_t addr, uint32_t mask, uint32_t val);
  void set(uint32_t addr, uint32_t bits) { rmw(addr, 0, bits); }
  void clear(uint32_t addr, uint32_t bits) { rmw(addr, bits, 0); }
  uint32_t l1_rr(uint32_t addr);
  void l1_wr(uint32_t addr, uint32_t val);
  bool poll_reg(uint32_t addr, uint32_t mask, uint32_t want, unsigned timeout_ms);

private:
  uint32_t translate_addr(uint32_t addr);
  uint32_t remap_l1(uint32_t addr);

  bool driver_own(std::string &error);
  bool wfsys_reset(std::string &error);
  bool dma_disable(bool force, std::string &error);
  bool dma_init(std::string &error);
  bool dma_enable(std::string &error);
  bool alloc_tx_ring(Ring &r, uint32_t reg_base, uint32_t count, bool with_txwi, std::string &error);
  bool alloc_rx_ring(Ring &r, uint32_t reg_base, uint32_t count, std::string &error);
  void program_ring(const Ring &r, bool is_rx);

  bool tx_ring_push(Ring &r, const void *data, size_t len, bool wait_done = false);
  void tx_ring_reclaim(Ring &r);
  bool rx_ring_pop(Ring &r, std::vector<uint8_t> &out);

  /* MCU commands */
  bool mcu_send(uint8_t cid, uint8_t ext_cid, uint8_t set_query,
                const void *payload, size_t len, bool wait_rsp,
                std::vector<uint8_t> *rsp = nullptr, unsigned timeout_ms = 3000);
  bool mcu_send_uni(uint16_t cid, const void *payload, size_t len,
                    bool wait_rsp, unsigned timeout_ms = 3000);
  bool mcu_wait_response(uint8_t seq, std::vector<uint8_t> &out, unsigned timeout_ms);
  bool mcu_send_scatter(const uint8_t *data, size_t len, std::string &error);

  /* Firmware loading */
  bool load_firmware(const std::string &fw_dir, std::string &error);
  bool load_patch(const std::string &path, std::string &error);
  bool load_ram(const std::string &path, std::string &error);
  int mcu_patch_sem_ctrl(bool get);
  bool mcu_init_download(uint32_t addr, uint32_t len, uint32_t mode);
  bool mcu_start_patch();
  bool mcu_start_firmware(uint32_t override_addr, uint32_t option);

  /* MAC / Channel / RX parsing */
  bool mac_init(std::string &error);
  bool mcu_set_eeprom();
  bool mcu_set_chan_cmd(uint8_t ext_cid, uint8_t ch, unsigned width_mhz);
  bool parse_rx_packet(const uint8_t *buf, size_t len, RxFrame &out);

  void log(const std::string &msg);

  Logger _log;
  RegProxy _proxy;
  DmaPool32 _dma;

  uint32_t _chip_id = 0;
  uint32_t _hw_rev = 0;
  uint32_t _l1_base = 0xffffffffu;
  uint8_t _mcu_seq = 0;
  uint16_t _tx_token = 0;

  uint8_t _channel = 149;
  unsigned _width_mhz = 80;
  std::array<uint8_t, 6> _mac{};
  bool _verbose = false;
  bool _dma_running = false;
  bool _fw_loaded = false;
  bool _rx_path_set = false;

  Ring _tx_data;
  Ring _tx_fwdl;
  Ring _tx_mcu;
  Ring _rx_mcu;
  Ring _rx_mcu_wa;
  Ring _rx_data;
};

} // namespace mtk
