#!/usr/bin/env python3
"""Host ASan/UBSan test for macOS software AWDL IOCTLs, MAC derivation, NAN disable,
synchronous sleep-ack (<50 ms), and ShengEthernet/WifiNet regressions."""
import os
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]

HARNESS = r"""
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "WifiAwdlCore.h"

static int g_checks = 0;
#define CHECK(cond)                                                               \
  do {                                                                            \
    g_checks++;                                                                   \
    if (!(cond)) {                                                                \
      fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);             \
      exit(1);                                                                    \
    }                                                                             \
  } while (0)

struct MockDriver {
  struct nw_wifi_awdl_status st{};
  int configure_calls = 0;
  int last_enable = -1;
  uint32_t last_mode = 0;
  int chanseq_calls = 0;
  int sleep_quiesce_calls = 0;
  int wake_calls = 0;
  int link_up = 0;
  std::vector<uint32_t> events;
};

static int m_configure(void *ctx, int enable, uint32_t mode, const uint8_t *mac) {
  auto *d = static_cast<MockDriver *>(ctx);
  d->configure_calls++;
  d->last_enable = enable;
  d->last_mode = mode;
  d->st.enabled = enable ? 1u : 0u;
  d->st.sync_enabled = enable ? 1u : 0u;
  d->st.oper_mode = enable ? mode : 0u;
  d->st.is_master = enable ? 1u : 0u;
  if (mac) memcpy(d->st.self_mac, mac, 6);
  if (mac) memcpy(d->st.master_mac, mac, 6);
  d->st.current_freq_mhz = enable ? 5220u : 0u;
  return 0;
}

static int m_set_chanseq(void *ctx, const uint16_t *freqs, size_t count) {
  auto *d = static_cast<MockDriver *>(ctx);
  d->chanseq_calls++;
  memset(d->st.chanseq, 0, sizeof(d->st.chanseq));
  for (size_t i = 0; i < count && i < 16u; i++) {
    if (freqs[i] == 2437u) d->st.chanseq[i] = 6u;
    else if (freqs[i] == 5220u) d->st.chanseq[i] = 44u;
    else if (freqs[i] == 5745u) d->st.chanseq[i] = 149u;
  }
  return 0;
}

static void m_status_get(void *ctx, struct nw_wifi_awdl_status *out) {
  auto *d = static_cast<MockDriver *>(ctx);
  *out = d->st;
}

static void m_country_get(void *, char cc[3]) {
  cc[0] = 'U'; cc[1] = 'S'; cc[2] = 0;
}

static void m_sleep_quiesce(void *ctx) {
  auto *d = static_cast<MockDriver *>(ctx);
  d->sleep_quiesce_calls++;
  d->st.enabled = 0u;
  d->st.sync_enabled = 0u;
  d->st.oper_mode = 0u;
}

static void m_post_event(void *ctx, uint32_t code, const void *, size_t) {
  auto *d = static_cast<MockDriver *>(ctx);
  d->events.push_back(code);
}

static void m_set_link(void *ctx, int up) {
  auto *d = static_cast<MockDriver *>(ctx);
  d->link_up = up;
}

static void m_wake(void *ctx) {
  auto *d = static_cast<MockDriver *>(ctx);
  d->wake_calls++;
}

int main() {
  // 1. Derived LAA MAC must be valid unicast LAA and distinct from primary en0 MAC.
  const uint8_t en0_mac[6] = { 0x02, 0x44, 0x55, 0x66, 0x77, 0x88 };
  uint8_t awdl_mac[6] = {};
  sheng_awdl_derive_mac(en0_mac, awdl_mac);
  CHECK((awdl_mac[0] & 0x03u) == 0x02u);
  CHECK(memcmp(en0_mac, awdl_mac, 6) != 0);

  // Also test globally-administered primary MAC.
  const uint8_t ga_mac[6] = { 0x3c, 0x22, 0xfb, 0x01, 0x02, 0x03 };
  sheng_awdl_derive_mac(ga_mac, awdl_mac);
  CHECK((awdl_mac[0] & 0x03u) == 0x02u);
  CHECK(memcmp(ga_mac, awdl_mac, 6) != 0);

  MockDriver drv;
  struct sheng_awdl_ioctl_state st;
  sheng_awdl_state_init(&st, en0_mac);
  const struct sheng_awdl_ops ops = {
    &drv, m_configure, m_set_chanseq, m_status_get, m_country_get,
    m_sleep_quiesce, m_post_event, m_set_link, m_wake
  };
  const struct sheng_awdl_errnos err = { EINVAL, EOPNOTSUPP };

  // 2. GET BSSID, country, card caps, supported channels, op mode.
  uint8_t buf[512];
  int32_t val = 0;
  uint32_t len = 6;
  CHECK(sheng_awdl_handle_ioctl(&st, &ops, &err, 0, SHENG_A80211_AWDL_BSSID, &val, &len, buf, sizeof(buf)) == 0);
  CHECK(len == 6 && memcmp(buf, kShengAwdlBssid, 6) == 0);

  len = 3;
  CHECK(sheng_awdl_handle_ioctl(&st, &ops, &err, 0, SHENG_A80211_COUNTRY_CODE, &val, &len, buf, sizeof(buf)) == 0);
  CHECK(buf[0] == 'U' && buf[1] == 'S' && buf[2] == 0);

  len = SHENG_WIFI_CAPS_BYTES;
  CHECK(sheng_awdl_handle_ioctl(&st, &ops, &err, 0, SHENG_A80211_CARD_CAPS, &val, &len, buf, sizeof(buf)) == 0);
  CHECK((buf[66u / 8u] & (1u << (66u % 8u))) != 0);

  len = 0; val = 0;
  CHECK(sheng_awdl_handle_ioctl(&st, &ops, &err, 0, SHENG_A80211_OP_MODE, &val, &len, nullptr, 0) == 0);
  CHECK(val == 0x80);

  // 3. SET OPER_MODE=1 enables AWDL, brings link up, and reports sync state = MASTER (2).
  uint32_t mode_req[2] = { 1u, 1u };
  memcpy(buf, mode_req, sizeof(mode_req));
  len = sizeof(mode_req); val = 0;
  CHECK(sheng_awdl_handle_ioctl(&st, &ops, &err, 1, SHENG_A80211_AWDL_OPER_MODE, &val, &len, buf, sizeof(buf)) == 0);
  CHECK(drv.configure_calls == 1 && drv.last_enable == 1 && drv.last_mode == 1u);
  CHECK(drv.link_up == 1);

  len = 0; val = 0;
  CHECK(sheng_awdl_handle_ioctl(&st, &ops, &err, 0, SHENG_A80211_AWDL_SYNC_STATE, &val, &len, nullptr, 0) == 0);
  CHECK(val == 2);

  // 4. SET/GET SYNC_CHANSEQ round-trip.
  uint8_t seq_in[16] = { 6, 0, 0, 0, 44, 0, 0, 0, 149, 0, 0, 0, 0, 0, 0, 0 };
  memcpy(buf, seq_in, 16);
  len = 16;
  CHECK(sheng_awdl_handle_ioctl(&st, &ops, &err, 1, SHENG_A80211_AWDL_SYNC_CHANSEQ, &val, &len, buf, sizeof(buf)) == 0);
  CHECK(drv.chanseq_calls == 1 && drv.st.chanseq[0] == 6u && drv.st.chanseq[4] == 44u && drv.st.chanseq[8] == 149u);

  len = 24;
  CHECK(sheng_awdl_handle_ioctl(&st, &ops, &err, 0, SHENG_A80211_AWDL_SYNC_CHANSEQ, &val, &len, buf, sizeof(buf)) == 0);
  CHECK(len == 24 && buf[8] == 6u && buf[12] == 44u && buf[16] == 149u);

  // 5. Peer DB export with 1 active peer.
  drv.st.peer_count = 1u;
  const uint8_t peer_mac[6] = { 0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0xff };
  memcpy(drv.st.peers[0].mac, peer_mac, 6);
  drv.st.peers[0].rssi_dbm = -48;
  drv.st.peers[0].version = 0x10u;
  drv.st.peers[0].last_freq_mhz = 5745u;
  drv.st.peers[0].age_ms = 250u;
  len = 64;
  CHECK(sheng_awdl_handle_ioctl(&st, &ops, &err, 0, SHENG_A80211_AWDL_PEER_DB, &val, &len, buf, sizeof(buf)) == 0);
  CHECK(len == 24u);
  CHECK(memcmp(buf + 8, peer_mac, 6) == 0);

  // 6. NAN IOCTL queries must cleanly return EOPNOTSUPP.
  len = 16;
  CHECK(sheng_awdl_handle_ioctl(&st, &ops, &err, 0, 232, &val, &len, buf, sizeof(buf)) == EOPNOTSUPP);
  CHECK(st.nan_rejects == 1u);

  // 7. Synchronous sleep-ack on kPower(0) must complete well under 50 ms and post
  //    kEvPowerChanged + APPLE80211_M_DRIVER_AVAILABLE.
  drv.events.clear();
  uint32_t pwr_off[3] = { 1u, 1u, 0u };
  memcpy(buf, pwr_off, sizeof(pwr_off));
  len = sizeof(pwr_off);
  auto t0 = std::chrono::steady_clock::now();
  CHECK(sheng_awdl_handle_ioctl(&st, &ops, &err, 1, SHENG_A80211_POWER, &val, &len, buf, sizeof(buf)) == 0);
  auto elapsed_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
      std::chrono::steady_clock::now() - t0).count();
  CHECK(elapsed_ms < 50);
  CHECK(drv.sleep_quiesce_calls == 1);
  CHECK(drv.link_up == 0);
  CHECK(st.sleep_acks == 1u && st.power_on == 0u && st.sleeping == 1u);
  CHECK(drv.events.size() == 2u);
  CHECK(drv.events[0] == SHENG_A80211_EV_POWER_CHANGED);
  CHECK(drv.events[1] == SHENG_A80211_EV_DRIVER_AVAILABLE);

  // 8. Wake notification posts APPLE80211_M_DRIVER_AVAILABLE again.
  drv.events.clear();
  sheng_awdl_handle_wake(&st, &ops);
  CHECK(st.sleeping == 0u);
  CHECK(drv.events.size() == 1u && drv.events[0] == SHENG_A80211_EV_DRIVER_AVAILABLE);

  printf("PASS: check-wifi-awdl-host (%d checks, sleep-ack=%lld ms)\n", g_checks, (long long)elapsed_ms);
  return 0;
}
"""


def main():
    compiler = shutil.which("clang++") or "c++"
    with tempfile.TemporaryDirectory(prefix="sheng-awdl-test-") as td:
        td_path = Path(td)
        src = td_path / "awdl_host_test.cpp"
        exe = td_path / "awdl_host_test"
        src.write_text(HARNESS)
        cmd = [
            compiler, "-std=c++17", "-O1", "-g",
            "-Wall", "-Wextra", "-Werror",
            "-fsanitize=address,undefined", "-fno-omit-frame-pointer",
            "-I", str(ROOT / "package"),
            "-I", str(ROOT / "drivers/Ath12kWifi/include"),
            str(src), "-o", str(exe),
        ]
        r = subprocess.run(cmd, capture_output=True, text=True)
        if r.returncode != 0:
            sys.stderr.write(r.stderr)
            raise SystemExit("FAIL: awdl_host_test compile failed")
        run = subprocess.run(
            [str(exe)],
            capture_output=True, text=True, timeout=30,
            env={**os.environ, "UBSAN_OPTIONS": "halt_on_error=1", "ASAN_OPTIONS": "detect_leaks=0"},
        )
        sys.stderr.write(run.stderr)
        if run.returncode != 0:
            raise SystemExit(f"FAIL: awdl_host_test exited with {run.returncode}")
        print(run.stdout, end="")

    awdl_src = (ROOT / "package/WifiAwdl.cpp").read_text()
    tap_pos = awdl_src.find("bpf_tap_in(ifp, DLT_EN10MB, m, nullptr, 0);")
    adj_pos = awdl_src.find("mbuf_adj(m, 14);")
    if "#include <net/bpf.h>" not in awdl_src or tap_pos < 0 or adj_pos < 0 or tap_pos >= adj_pos:
        raise SystemExit("FAIL: WifiAwdl.cpp must include <net/bpf.h> and call bpf_tap_in before mbuf_adj(m, 14)")
    print("PASS: WifiAwdl.cpp RX BPF tap ordering check")


if __name__ == "__main__":
    main()
