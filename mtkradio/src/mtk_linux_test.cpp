// SPDX-License-Identifier: GPL-2.0-only
/*
 * Linux vfio-pci bring-up harness for MtkDevice (mtk_dev.cpp).
 *
 * Usage (with 0000:04:00.0 bound to vfio-pci):
 *   sudo ./mtkradio_linux --probe
 *   sudo ./mtkradio_linux --boot-test [channel] [--firmware DIR] [--verbose]
 */
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#include "mtk_dev.h"
#include "mtk_platform.h"

namespace {

volatile sig_atomic_t g_stop = 0;
void on_sig(int) { g_stop = 1; }

void log_line(const std::string &line) {
  std::fprintf(stderr, "[mtk-vfio] %s\n", line.c_str());
  std::fflush(stderr);
}

bool is_awdl_bssid(const uint8_t *frame, size_t len) {
  if (len < 22) return false;
  static constexpr uint8_t kAwdl[6] = {0x00, 0x25, 0x00, 0xff, 0x94, 0x73};
  return std::memcmp(frame + 16, kAwdl, 6) == 0;
}

} // namespace

int main(int argc, char **argv) {
  std::signal(SIGINT, on_sig);
  std::signal(SIGTERM, on_sig);

  bool probe_only = false;
  uint8_t channel = 149;
  unsigned width = 80;
  unsigned sniff_sec = 8;
  mtk::MtkDevice::Options opts;
  opts.firmware_dir = "/home/hq/Desktop/MTKAWDL/nekodrop/mtkradio/firmware";

  for (int i = 1; i < argc; i++) {
    std::string a = argv[i];
    auto next = [&]() -> std::string { return (i + 1 < argc) ? argv[++i] : ""; };
    if (a == "--probe") probe_only = true;
    else if (a == "--boot-test") probe_only = false;
    else if (a == "--width") width = static_cast<unsigned>(std::atoi(next().c_str()));
    else if (a == "--firmware") opts.firmware_dir = next();
    else if (a == "--seconds") sniff_sec = static_cast<unsigned>(std::atoi(next().c_str()));
    else if (a == "--verbose") opts.verbose = true;
    else if (a[0] != '-') channel = static_cast<uint8_t>(std::atoi(a.c_str()));
  }
  if (channel <= 14) width = 20;

  mtk::MtkDevice dev(log_line);
  std::string err;

  if (probe_only) {
    if (!dev.probe(err)) {
      log_line("PROBE FAILED: " + err);
      return 1;
    }
    log_line("PROBE OK!");
    return 0;
  }

  if (!dev.open(opts, err)) {
    log_line("OPEN FAILED: " + err);
    return 1;
  }

  const uint8_t mac[6] = {0x02, 0x79, 0x22, 0xaa, 0xbb, 0xcc};
  if (!dev.start_monitor(channel, width, mac)) {
    log_line("start_monitor failed on ch " + std::to_string(channel));
    return 1;
  }

  log_line("sniffing ch " + std::to_string(channel) + " (" + std::to_string(width) +
           " MHz) for " + std::to_string(sniff_sec) + "s...");

  /* Also verify raw 802.11 TX ring injection with a test AWDL Vendor-Specific Action frame. */
  const uint8_t test_awdl_frame[36] = {
      0xd0, 0x00, 0x00, 0x00,                         /* Action (No-Ack) */
      0x00, 0x25, 0x00, 0xff, 0x94, 0x73,             /* DA: AWDL multicast */
      0x02, 0x79, 0x22, 0xaa, 0xbb, 0xcc,             /* SA: our local MAC */
      0x00, 0x25, 0x00, 0xff, 0x94, 0x73,             /* BSSID: AWDL BSSID */
      0x10, 0x00,                                     /* SeqCtl = 1 */
      0x7f, 0x00, 0x17, 0xf2, 0x08, 0x00, 0x00, 0x00, /* Apple AWDL OUI header */
      0x00, 0x00, 0x00, 0x00};
  const bool tx_ok = dev.transmit(test_awdl_frame, sizeof(test_awdl_frame), 6);
  if (opts.verbose) {
    log_line(std::string("test TX injection: ") + (tx_ok ? "queued OK" : "FAILED"));
  }
  uint64_t total = 0, awdl = 0;
  const uint64_t end_ms = mtk::plat::now_ms() + sniff_sec * 1000ULL;
  while (!g_stop && mtk::plat::now_ms() < end_ms) {
    const size_t n = dev.poll([&](const mtk::RxFrame &f) {
      total++;
      if (is_awdl_bssid(f.data, f.len)) {
        awdl++;
        if (awdl <= 5) {
          log_line("AWDL frame #" + std::to_string(awdl) + " len=" + std::to_string(f.len) +
                   " ch=" + std::to_string(f.channel) + " dbm=" + std::to_string(f.dbm));
        }
      }
    });
    if (n == 0) mtk::plat::sleep_ms(1);
  }
  log_line("done: total_80211=" + std::to_string(total) + " awdl_frames=" + std::to_string(awdl));
  dev.close();
  return 0;
}
