#!/usr/bin/env python3
"""Host ASan/UBSan test for macOS 27 software AWDL IOCTLs, MAC derivation,
CN/global social channels, wifip2pd/CoreWiFi struct alignment, NAN disable,
synchronous sleep-ack (<50 ms), and ShengEthernet/WifiAwdl invariants."""
import os
import re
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
  char country[3] = { 'X', 'X', 0 };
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
  d->st.current_freq_mhz = enable ? 5745u : 0u;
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

static void m_country_get(void *ctx, char cc[3]) {
  auto *d = static_cast<MockDriver *>(ctx);
  memcpy(cc, d->country, 3);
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

  // 2. CoreWiFi / airportd virtual interface identity & caps (macOS 27).
  uint8_t buf[4096];
  int32_t val = 0;
  uint32_t len = 0;

  // VIRTUAL_IF_ROLE (96): both len=0 (user client 4 B) and len=4 (ioctl) return 6 (AWDL).
  CHECK(sheng_awdl_handle_ioctl(&st, &ops, &err, 0, SHENG_A80211_VIRTUAL_IF_ROLE, &val, &len, nullptr, 0) == 0);
  CHECK(val == 6);
  len = 4; val = 0;
  CHECK(sheng_awdl_handle_ioctl(&st, &ops, &err, 0, SHENG_A80211_VIRTUAL_IF_ROLE, &val, &len, buf, sizeof(buf)) == 0);
  uint32_t role_out = 0;
  memcpy(&role_out, buf, 4);
  CHECK(len == 4 && role_out == 6u);

  // VIRTUAL_IF_PARENT (97): returns "en0".
  len = 16;
  CHECK(sheng_awdl_handle_ioctl(&st, &ops, &err, 0, SHENG_A80211_VIRTUAL_IF_PARENT, &val, &len, buf, sizeof(buf)) == 0);
  CHECK(len == 16 && strcmp(reinterpret_cast<char *>(buf), "en0") == 0);

  // BSSID (9): returns fixed Apple AWDL BSSID 00:25:00:FF:94:73.
  len = 6;
  CHECK(sheng_awdl_handle_ioctl(&st, &ops, &err, 0, SHENG_A80211_BSSID, &val, &len, buf, sizeof(buf)) == 0);
  CHECK(len == 6 && memcmp(buf, kShengAwdlBssid, 6) == 0);

  // CARD_CAPS (12): 23-byte raw bitmap, bit 32 (AWDL) SET, bit 72 (NAN) CLEAR.
  len = SHENG_AWDL_CAPS_BYTES;
  CHECK(sheng_awdl_handle_ioctl(&st, &ops, &err, 0, SHENG_A80211_CARD_CAPS, &val, &len, buf, sizeof(buf)) == 0);
  CHECK(len == 23u);
  CHECK((buf[32u / 8u] & (1u << (32u % 8u))) != 0);
  CHECK((buf[72u / 8u] & (1u << (72u % 8u))) == 0);

  len = 0; val = 0;
  CHECK(sheng_awdl_handle_ioctl(&st, &ops, &err, 0, SHENG_A80211_OP_MODE, &val, &len, nullptr, 0) == 0);
  CHECK(val == 0x80);

  // 3. Country-code auto-refresh & explicit CN social channel update (ch 6 + ch 149).
  drv.country[0] = 'C'; drv.country[1] = 'N'; drv.country[2] = 0;
  len = 3;
  CHECK(sheng_awdl_handle_ioctl(&st, &ops, &err, 0, SHENG_A80211_COUNTRY_CODE, &val, &len, buf, sizeof(buf)) == 0);
  CHECK(buf[0] == 'C' && buf[1] == 'N' && buf[2] == 0);
  CHECK(st.master_chan == 149u && st.sec_master_chan == 6u);

  // GET PREF_CHANNELS (244, 12 B) must succeed (NOT blocked as NAN!) and report CN (149, 6).
  len = 12;
  CHECK(sheng_awdl_handle_ioctl(&st, &ops, &err, 0, SHENG_A80211_AWDL_PREF_CHANNELS, &val, &len, buf, sizeof(buf)) == 0);
  uint32_t pref[3] = {};
  memcpy(pref, buf, sizeof(pref));
  CHECK(len == 12u && pref[0] == 1u && pref[1] == 149u && pref[2] == 6u);

  // SET COUNTRY_CODE "CN" pushes CN chanseq (ch 6 + ch 149) and posts EV_COUNTRY_CODE (11).
  drv.events.clear();
  buf[0] = 'c'; buf[1] = 'n'; buf[2] = 0;
  len = 3;
  CHECK(sheng_awdl_handle_ioctl(&st, &ops, &err, 1, SHENG_A80211_COUNTRY_CODE, &val, &len, buf, sizeof(buf)) == 0);
  CHECK(drv.chanseq_calls == 1 && drv.st.chanseq[0] == 6u && drv.st.chanseq[8] == 149u && drv.st.chanseq[4] == 0u);
  CHECK(drv.events.size() == 1u && drv.events[0] == SHENG_A80211_EV_COUNTRY_CODE);

  // 4a. Idle SUSPEND/RESUME (airportd SUSPEND AWDL during en0 join -> wifip2pd OPER_MODE=2,
  //     then RESUME -> OPER_MODE=0) must NOT activate AWDL or flap link_on/link_off when idle.
  {
    uint32_t mode_out[2] = { 99u, 99u };
    len = sizeof(mode_out);
    CHECK(sheng_awdl_handle_ioctl(&st, &ops, &err, 0, SHENG_A80211_AWDL_OPER_MODE, &val, &len, buf, sizeof(buf)) == 0);
    memcpy(mode_out, buf, sizeof(mode_out));
    CHECK(len == 8u && mode_out[1] == SHENG_AWDL_OPER_MODE_AUTO);

    drv.events.clear();
    uint32_t suspend_req[2] = { 0u, SHENG_AWDL_OPER_MODE_SUSPENDED };
    memcpy(buf, suspend_req, sizeof(suspend_req));
    len = sizeof(suspend_req); val = 0;
    CHECK(sheng_awdl_handle_ioctl(&st, &ops, &err, 1, SHENG_A80211_AWDL_OPER_MODE, &val, &len, buf, sizeof(buf)) == 0);
    CHECK(drv.configure_calls == 0 && drv.link_up == 0 && drv.events.empty());
    CHECK(st.oper_mode == SHENG_AWDL_OPER_MODE_SUSPENDED && st.sync_enabled == 0u);

    len = sizeof(mode_out);
    CHECK(sheng_awdl_handle_ioctl(&st, &ops, &err, 0, SHENG_A80211_AWDL_OPER_MODE, &val, &len, buf, sizeof(buf)) == 0);
    memcpy(mode_out, buf, sizeof(mode_out));
    CHECK(len == 8u && mode_out[1] == SHENG_AWDL_OPER_MODE_SUSPENDED);

    // Invalid OPER_MODE (>= 3) must return EINVAL without changing state.
    uint32_t bad_mode_req[2] = { 0u, 3u };
    memcpy(buf, bad_mode_req, sizeof(bad_mode_req));
    len = sizeof(bad_mode_req); val = 0;
    CHECK(sheng_awdl_handle_ioctl(&st, &ops, &err, 1, SHENG_A80211_AWDL_OPER_MODE, &val, &len, buf, sizeof(buf)) == EINVAL);
    CHECK(st.oper_mode == SHENG_AWDL_OPER_MODE_SUSPENDED);

    // RESUME (OPER_MODE = 0 AUTO) while idle must keep AWDL OFF (no spurious link_on/link_off).
    uint32_t auto_req[2] = { 0u, SHENG_AWDL_OPER_MODE_AUTO };
    memcpy(buf, auto_req, sizeof(auto_req));
    len = sizeof(auto_req); val = 0;
    CHECK(sheng_awdl_handle_ioctl(&st, &ops, &err, 1, SHENG_A80211_AWDL_OPER_MODE, &val, &len, buf, sizeof(buf)) == 0);
    CHECK(drv.configure_calls == 0 && drv.link_up == 0 && drv.events.empty());
    CHECK(st.oper_mode == SHENG_AWDL_OPER_MODE_AUTO && st.sync_enabled == 0u);

    // MANUAL (OPER_MODE = 1) while idle stays OFF and reports MANUAL on GET.
    uint32_t manual_req[2] = { 0u, SHENG_AWDL_OPER_MODE_MANUAL };
    memcpy(buf, manual_req, sizeof(manual_req));
    len = sizeof(manual_req); val = 0;
    CHECK(sheng_awdl_handle_ioctl(&st, &ops, &err, 1, SHENG_A80211_AWDL_OPER_MODE, &val, &len, buf, sizeof(buf)) == 0);
    CHECK(drv.configure_calls == 0 && drv.link_up == 0 && st.oper_mode == SHENG_AWDL_OPER_MODE_MANUAL);
    len = sizeof(mode_out);
    CHECK(sheng_awdl_handle_ioctl(&st, &ops, &err, 0, SHENG_A80211_AWDL_OPER_MODE, &val, &len, buf, sizeof(buf)) == 0);
    memcpy(mode_out, buf, sizeof(mode_out));
    CHECK(len == 8u && mode_out[1] == SHENG_AWDL_OPER_MODE_MANUAL);

    // Back to AUTO (0) before active tests.
    memcpy(buf, auto_req, sizeof(auto_req));
    len = sizeof(auto_req); val = 0;
    CHECK(sheng_awdl_handle_ioctl(&st, &ops, &err, 1, SHENG_A80211_AWDL_OPER_MODE, &val, &len, buf, sizeof(buf)) == 0);
  }

  // 4b. SET PEER_TRAFFIC_REGISTRATION (164, 184 B, active=1 at offset 0x90) activates AWDL & link.
  drv.events.clear();
  memset(buf, 0, 184);
  uint32_t ver1 = 1u, active1 = 1u;
  memcpy(buf, &ver1, 4);
  memcpy(buf + 0x90, &active1, 4);
  len = 184;
  CHECK(sheng_awdl_handle_ioctl(&st, &ops, &err, 1, SHENG_A80211_AWDL_PEER_TRAFFIC, &val, &len, buf, sizeof(buf)) == 0);
  CHECK(drv.configure_calls == 1 && drv.last_enable == 1 && drv.last_mode == 1u && drv.link_up == 1);
  CHECK(st.peer_traffic_active == 1u && st.sync_enabled == 1u && st.oper_mode == SHENG_AWDL_OPER_MODE_AUTO);
  CHECK(drv.events.size() == 1u && drv.events[0] == SHENG_A80211_EV_AWDL_SYNC_STATE);
  CHECK(SHENG_A80211_EV_AWDL_SYNC_STATE == 46);

  // GET OPER_MODE (217) must stay AUTO (0), NOT leak driver internal mode (1).
  {
    uint32_t mode_out[2] = { 99u, 99u };
    len = sizeof(mode_out);
    CHECK(sheng_awdl_handle_ioctl(&st, &ops, &err, 0, SHENG_A80211_AWDL_OPER_MODE, &val, &len, buf, sizeof(buf)) == 0);
    memcpy(mode_out, buf, sizeof(mode_out));
    CHECK(len == 8u && mode_out[1] == SHENG_AWDL_OPER_MODE_AUTO);

    // GET SYNC_ENABLED (117, 12 B) reports enabled=1 at offset +8 (w[2]), matching wifip2pd.
    uint32_t sync_en[3] = {};
    len = sizeof(sync_en);
    CHECK(sheng_awdl_handle_ioctl(&st, &ops, &err, 0, SHENG_A80211_AWDL_SYNC_ENABLED, &val, &len, buf, sizeof(buf)) == 0);
    memcpy(sync_en, buf, sizeof(sync_en));
    CHECK(len == 12u && sync_en[0] == 1u && sync_en[2] == 1u);
  }

  // 5a. Active AWDL -> SUSPEND (OPER_MODE = 2) quiesces radio & drops link;
  //     RESUME (OPER_MODE = 0 AUTO) re-activates because peer_traffic_active > 0.
  {
    drv.events.clear();
    uint32_t suspend_req[2] = { 0u, SHENG_AWDL_OPER_MODE_SUSPENDED };
    memcpy(buf, suspend_req, sizeof(suspend_req));
    len = sizeof(suspend_req); val = 0;
    CHECK(sheng_awdl_handle_ioctl(&st, &ops, &err, 1, SHENG_A80211_AWDL_OPER_MODE, &val, &len, buf, sizeof(buf)) == 0);
    CHECK(drv.configure_calls == 2 && drv.last_enable == 0 && drv.last_mode == 0u && drv.link_up == 0);
    CHECK(st.oper_mode == SHENG_AWDL_OPER_MODE_SUSPENDED && st.sync_enabled == 0u && st.peer_traffic_active == 1u);
    CHECK(drv.events.size() == 1u && drv.events[0] == SHENG_A80211_EV_AWDL_SYNC_STATE);

    len = 24;
    CHECK(sheng_awdl_handle_ioctl(&st, &ops, &err, 0, SHENG_A80211_AWDL_SYNC_STATE, &val, &len, buf, sizeof(buf)) == 0);
    uint32_t sync_st[2] = {};
    memcpy(sync_st, buf, sizeof(sync_st));
    CHECK(len == 24u && sync_st[0] == 1u && sync_st[1] == 0u);

    uint32_t sync_en[3] = {};
    len = sizeof(sync_en);
    CHECK(sheng_awdl_handle_ioctl(&st, &ops, &err, 0, SHENG_A80211_AWDL_SYNC_ENABLED, &val, &len, buf, sizeof(buf)) == 0);
    memcpy(sync_en, buf, sizeof(sync_en));
    CHECK(len == 12u && sync_en[2] == 0u);

    // RESUME (OPER_MODE = 0 AUTO) restores active AWDL & MASTER state.
    drv.events.clear();
    uint32_t auto_req[2] = { 0u, SHENG_AWDL_OPER_MODE_AUTO };
    memcpy(buf, auto_req, sizeof(auto_req));
    len = sizeof(auto_req); val = 0;
    CHECK(sheng_awdl_handle_ioctl(&st, &ops, &err, 1, SHENG_A80211_AWDL_OPER_MODE, &val, &len, buf, sizeof(buf)) == 0);
    CHECK(drv.configure_calls == 3 && drv.last_enable == 1 && drv.last_mode == 1u && drv.link_up == 1);
    CHECK(st.oper_mode == SHENG_AWDL_OPER_MODE_AUTO && st.sync_enabled == 1u);
    CHECK(drv.events.size() == 1u && drv.events[0] == SHENG_A80211_EV_AWDL_SYNC_STATE);

    len = 24;
    CHECK(sheng_awdl_handle_ioctl(&st, &ops, &err, 0, SHENG_A80211_AWDL_SYNC_STATE, &val, &len, buf, sizeof(buf)) == 0);
    memcpy(sync_st, buf, sizeof(sync_st));
    CHECK(len == 24u && sync_st[0] == 1u && sync_st[1] == 2u);
  }

  // 5b. Unregistering PEER_TRAFFIC (active=0) turns AWDL OFF; demand arriving while SUSPENDED
  //     stays suppressed until RESUME (AUTO); SYNC_ENABLED (117, 12 B offset +8) respects SUSPEND.
  {
    memset(buf, 0, 184);
    memcpy(buf, &ver1, 4);
    len = 184;
    CHECK(sheng_awdl_handle_ioctl(&st, &ops, &err, 1, SHENG_A80211_AWDL_PEER_TRAFFIC, &val, &len, buf, sizeof(buf)) == 0);
    CHECK(st.peer_traffic_active == 0u && st.sync_enabled == 0u && drv.last_enable == 0 && drv.link_up == 0);

    // Suspend while OFF, then send PEER_TRAFFIC(active=1) + SYNC_ENABLED(1): must stay OFF.
    uint32_t suspend_req[2] = { 0u, SHENG_AWDL_OPER_MODE_SUSPENDED };
    memcpy(buf, suspend_req, sizeof(suspend_req));
    len = sizeof(suspend_req);
    CHECK(sheng_awdl_handle_ioctl(&st, &ops, &err, 1, SHENG_A80211_AWDL_OPER_MODE, &val, &len, buf, sizeof(buf)) == 0);
    int cfg_before = drv.configure_calls;

    memset(buf, 0, 184);
    memcpy(buf, &ver1, 4);
    memcpy(buf + 0x90, &active1, 4);
    len = 184;
    CHECK(sheng_awdl_handle_ioctl(&st, &ops, &err, 1, SHENG_A80211_AWDL_PEER_TRAFFIC, &val, &len, buf, sizeof(buf)) == 0);
    CHECK(st.peer_traffic_active == 1u && st.sync_enabled == 0u && drv.configure_calls == cfg_before && drv.link_up == 0);

    uint32_t sync_set_on[3] = { 1u, 0u, 1u };
    memcpy(buf, sync_set_on, sizeof(sync_set_on));
    len = sizeof(sync_set_on);
    CHECK(sheng_awdl_handle_ioctl(&st, &ops, &err, 1, SHENG_A80211_AWDL_SYNC_ENABLED, &val, &len, buf, sizeof(buf)) == 0);
    CHECK(st.sync_requested == 1u && st.sync_enabled == 0u && drv.configure_calls == cfg_before && drv.link_up == 0);

    // Resume (OPER_MODE = 0 AUTO) activates deferred demand.
    uint32_t auto_req[2] = { 0u, SHENG_AWDL_OPER_MODE_AUTO };
    memcpy(buf, auto_req, sizeof(auto_req));
    len = sizeof(auto_req);
    CHECK(sheng_awdl_handle_ioctl(&st, &ops, &err, 1, SHENG_A80211_AWDL_OPER_MODE, &val, &len, buf, sizeof(buf)) == 0);
    CHECK(drv.last_enable == 1 && drv.link_up == 1 && st.sync_enabled == 1u);

    // Explicit SET SYNC_ENABLED = 0 turns AWDL OFF.
    uint32_t sync_set_off[3] = { 1u, 0u, 0u };
    memcpy(buf, sync_set_off, sizeof(sync_set_off));
    len = sizeof(sync_set_off);
    CHECK(sheng_awdl_handle_ioctl(&st, &ops, &err, 1, SHENG_A80211_AWDL_SYNC_ENABLED, &val, &len, buf, sizeof(buf)) == 0);
    CHECK(drv.last_enable == 0 && drv.link_up == 0 && st.sync_enabled == 0u && st.sync_requested == 0u && st.peer_traffic_active == 0u);

    // Re-activate via PEER_TRAFFIC(active=1) for downstream chanseq/sleep tests.
    memset(buf, 0, 184);
    memcpy(buf, &ver1, 4);
    memcpy(buf + 0x90, &active1, 4);
    len = 184;
    CHECK(sheng_awdl_handle_ioctl(&st, &ops, &err, 1, SHENG_A80211_AWDL_PEER_TRAFFIC, &val, &len, buf, sizeof(buf)) == 0);
    CHECK(drv.last_enable == 1 && drv.link_up == 1 && st.peer_traffic_active == 1u);
  }

  // 6. macOS 27 400-byte SYNC_CHANSEQ (129) GET & SET round-trip.
  len = SHENG_AWDL_CHANSEQ_WIRE_BYTES;
  CHECK(sheng_awdl_handle_ioctl(&st, &ops, &err, 0, SHENG_A80211_AWDL_SYNC_CHANSEQ, &val, &len, buf, sizeof(buf)) == 0);
  CHECK(len == 400u);
  CHECK(buf[4] == 3u && buf[5] == 16u && buf[6] == 1u);
  struct sheng_wifi_channel ch0{}, ch8{};
  memcpy(&ch0, buf + 12u + 0u * 12u, sizeof(ch0));
  memcpy(&ch8, buf + 12u + 8u * 12u, sizeof(ch8));
  CHECK(ch0.channel == 6u && (ch0.flags & SHENG_APPLE80211_C_FLAG_2GHZ) != 0);
  CHECK(ch8.channel == 149u && (ch8.flags & SHENG_APPLE80211_C_FLAG_5GHZ) != 0);

  // Modify slot 4 to ch 44 in the 400-byte wire struct and SET back.
  struct sheng_wifi_channel ch4 = { 1u, 44u, SHENG_APPLE80211_C_FLAG_5GHZ | SHENG_APPLE80211_C_FLAG_20MHZ };
  memcpy(buf + 12u + 4u * 12u, &ch4, sizeof(ch4));
  len = 400u;
  CHECK(sheng_awdl_handle_ioctl(&st, &ops, &err, 1, SHENG_A80211_AWDL_SYNC_CHANSEQ, &val, &len, buf, sizeof(buf)) == 0);
  CHECK(drv.st.chanseq[0] == 6u && drv.st.chanseq[4] == 44u && drv.st.chanseq[8] == 149u);

  // 7. SERVICE_PARAMS (239) succeeds, ELECTION_PARAMS (155, 56 B), STATISTICS (223, 3752 B),
  //    SOCIAL_SLOTS (163, 8 B), SYNC_PARAMS (116, 24 B), PEER_DB (203).
  len = 16;
  CHECK(sheng_awdl_handle_ioctl(&st, &ops, &err, 1, SHENG_A80211_AWDL_SERVICE_PARAMS, &val, &len, buf, sizeof(buf)) == 0);

  len = 56;
  CHECK(sheng_awdl_handle_ioctl(&st, &ops, &err, 0, SHENG_A80211_AWDL_ELECTION_PARAMS, &val, &len, buf, sizeof(buf)) == 0);
  CHECK(len == 56u);

  len = 3752;
  CHECK(sheng_awdl_handle_ioctl(&st, &ops, &err, 0, SHENG_A80211_AWDL_STATISTICS, &val, &len, buf, sizeof(buf)) == 0);
  CHECK(len == 3752u);

  len = 24;
  CHECK(sheng_awdl_handle_ioctl(&st, &ops, &err, 0, SHENG_A80211_AWDL_SYNC_PARAMS, &val, &len, buf, sizeof(buf)) == 0);
  CHECK(len == 24u);

  memset(buf, 0, 8);
  memcpy(buf, &ver1, 4);
  buf[4] = 3u;
  len = 8;
  CHECK(sheng_awdl_handle_ioctl(&st, &ops, &err, 1, SHENG_A80211_AWDL_SOCIAL_SLOTS, &val, &len, buf, sizeof(buf)) == 0);
  len = 8;
  CHECK(sheng_awdl_handle_ioctl(&st, &ops, &err, 0, SHENG_A80211_AWDL_SOCIAL_SLOTS, &val, &len, buf, sizeof(buf)) == 0);
  CHECK(len == 8u && buf[4] == 3u);

  drv.st.peer_count = 1u;
  const uint8_t peer_mac[6] = { 0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0xff };
  memcpy(drv.st.peers[0].mac, peer_mac, 6);
  drv.st.peers[0].rssi_dbm = -48;
  drv.st.peers[0].version = 0x10u;
  drv.st.peers[0].last_freq_mhz = 5745u;
  drv.st.peers[0].age_ms = 250u;
  len = 64;
  CHECK(sheng_awdl_handle_ioctl(&st, &ops, &err, 0, SHENG_A80211_AWDL_PEER_DB, &val, &len, buf, sizeof(buf)) == 0);
  CHECK(len == 24u && memcmp(buf + 8, peer_mac, 6) == 0);

  // 8. Real NAN IOCTL (268 = NAN_ENABLED) must return EOPNOTSUPP and increment nan_rejects;
  //    llw0 create (293) returns EOPNOTSUPP without counting as NAN.
  len = 16;
  CHECK(sheng_awdl_handle_ioctl(&st, &ops, &err, 0, 268, &val, &len, buf, sizeof(buf)) == EOPNOTSUPP);
  CHECK(st.nan_rejects == 1u);
  len = 24;
  CHECK(sheng_awdl_handle_ioctl(&st, &ops, &err, 1, SHENG_A80211_LLW_IF_CREATE, &val, &len, buf, sizeof(buf)) == EOPNOTSUPP);
  CHECK(st.nan_rejects == 1u);

  // 9. Synchronous sleep-ack on kPower(0) must complete well under 50 ms and post
  //    kEvPowerChanged (1) + APPLE80211_M_DRIVER_AVAILABLE (55).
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
  CHECK(st.sleep_acks == 1u && st.power_on == 0u && st.sleeping == 1u && st.peer_traffic_active == 0u);
  CHECK(drv.events.size() == 2u);
  CHECK(drv.events[0] == SHENG_A80211_EV_POWER_CHANGED);
  CHECK(drv.events[1] == SHENG_A80211_EV_DRIVER_AVAILABLE);
  CHECK(SHENG_A80211_EV_DRIVER_AVAILABLE == 55);

  // 10. Wake notification posts APPLE80211_M_DRIVER_AVAILABLE (55) again.
  drv.events.clear();
  sheng_awdl_handle_wake(&st, &ops);
  CHECK(st.sleeping == 0u);
  CHECK(drv.events.size() == 1u && drv.events[0] == SHENG_A80211_EV_DRIVER_AVAILABLE);

  // 11. IO80211 IOUC event pipe ring layout, wraparound 'P' padding, consumer roundtrip, and bounds hardening.
  static_assert(sizeof(sheng_awdl_iouc_event_meta) == 0x30u, "IOUC event metadata must be 48 bytes");
  static_assert(offsetof(sheng_awdl_iouc_event_meta, state) == 0x00u, "state offset");
  static_assert(offsetof(sheng_awdl_iouc_event_meta, flags) == 0x04u, "flags offset");
  static_assert(offsetof(sheng_awdl_iouc_event_meta, sequence) == 0x06u, "sequence offset");
  static_assert(offsetof(sheng_awdl_iouc_event_meta, timestamp_sec) == 0x08u, "timestamp_sec offset");
  static_assert(offsetof(sheng_awdl_iouc_event_meta, timestamp_usec) == 0x10u, "timestamp_usec offset");
  static_assert(offsetof(sheng_awdl_iouc_event_meta, payload_length) == 0x18u, "payload_length offset");
  static_assert(offsetof(sheng_awdl_iouc_event_meta, padding) == 0x1au, "padding offset");
  static_assert(offsetof(sheng_awdl_iouc_event_meta, event_code) == 0x1cu, "event_code offset");
  static_assert(offsetof(sheng_awdl_iouc_event_meta, ifname) == 0x20u, "ifname offset");
  {
    constexpr uint32_t kTestRing = 4096u;
    uint8_t ring[kTestRing];
    memset(ring, 0xaa, sizeof(ring));
    volatile sheng_awdl_iouc_ring_state rstate = { 0u, 0u };
    uint16_t seq = 0u;

    auto consume_one = [&](uint32_t &out_code, uint16_t &out_seq, std::vector<uint8_t> &out_payload) -> bool {
      uint32_t r = rstate.read_offset;
      const uint32_t w = rstate.write_offset;
      while (r != w) {
        uint32_t word = 0u;
        memcpy(&word, ring + r, 4u);
        if (word == SHENG_AWDL_IOUC_STATE_PAD || (kTestRing - r) < sizeof(sheng_awdl_iouc_event_meta)) {
          r = (r + 4u) % kTestRing;
          rstate.read_offset = r;
          continue;
        }
        sheng_awdl_iouc_event_meta m{};
        memcpy(&m, ring + r, sizeof(m));
        CHECK(m.state == SHENG_AWDL_IOUC_STATE_VALID);
        CHECK(strcmp(m.ifname, "awdl0") == 0);
        CHECK(((m.payload_length + m.padding) & 3u) == 0u);
        CHECK(r + sizeof(m) + m.payload_length + m.padding <= kTestRing);
        out_code = m.event_code;
        out_seq = m.sequence;
        out_payload.assign(ring + r + sizeof(m), ring + r + sizeof(m) + m.payload_length);
        for (uint16_t p = 0; p < m.padding; ++p) {
          CHECK(ring[r + sizeof(m) + m.payload_length + p] == 0u);
        }
        r = (r + static_cast<uint32_t>(sizeof(m)) + m.payload_length + m.padding) % kTestRing;
        rstate.read_offset = r;
        return true;
      }
      return false;
    };

    // Stream 120 variable-sized events across multiple wraparounds (exercises 'P' tail padding & exact-end wrap).
    const size_t lens[] = { 0u, 1u, 2u, 3u, 4u, 7u, 19u, 64u, 113u };
    for (int i = 0; i < 120; ++i) {
      const size_t plen = lens[i % (sizeof(lens) / sizeof(lens[0]))];
      std::vector<uint8_t> p(plen);
      for (size_t j = 0; j < plen; ++j) p[j] = static_cast<uint8_t>((i * 13 + j) & 0xff);
      CHECK(sheng_awdl_iouc_ring_write(ring, kTestRing, &rstate, &seq,
                                       static_cast<uint32_t>(40 + (i % 16)), "awdl0",
                                       plen ? p.data() : nullptr, plen,
                                       1700000000ULL + static_cast<uint64_t>(i), 123456ULL) == 1);
      uint32_t got_code = 0u;
      uint16_t got_seq = 0u;
      std::vector<uint8_t> got_p;
      CHECK(consume_one(got_code, got_seq, got_p));
      CHECK(got_code == static_cast<uint32_t>(40 + (i % 16)));
      CHECK(got_seq == static_cast<uint16_t>(i + 1));
      CHECK(got_p == p);
    }
    CHECK(rstate.read_offset == rstate.write_offset);

    // Full-ring rejection must not corrupt unread entries or advance write_offset onto read_offset.
    rstate.read_offset = 0u;
    rstate.write_offset = 0u;
    int queued = 0;
    uint8_t chunk[200];
    memset(chunk, 0x5a, sizeof(chunk));
    while (sheng_awdl_iouc_ring_write(ring, kTestRing, &rstate, &seq, 46u, "awdl0", chunk, sizeof(chunk), 1ULL, 2ULL) == 1) {
      queued++;
      CHECK(queued <= 32);
    }
    CHECK(queued >= 15);
    CHECK(rstate.write_offset != rstate.read_offset);
    int drained = 0;
    uint32_t dc = 0u; uint16_t ds = 0u; std::vector<uint8_t> dp;
    while (consume_one(dc, ds, dp)) {
      CHECK(dc == 46u && dp.size() == sizeof(chunk));
      drained++;
    }
    CHECK(drained == queued);

    // Untrusted userspace corruption / oversized payload rejection.
    rstate.read_offset = kTestRing + 4u;
    CHECK(sheng_awdl_iouc_ring_write(ring, kTestRing, &rstate, &seq, 1u, "awdl0", nullptr, 0u, 0ULL, 0ULL) == 0);
    rstate.read_offset = 3u;
    CHECK(sheng_awdl_iouc_ring_write(ring, kTestRing, &rstate, &seq, 1u, "awdl0", nullptr, 0u, 0ULL, 0ULL) == 0);
    rstate.read_offset = 0u; rstate.write_offset = 0u;
    CHECK(sheng_awdl_iouc_ring_write(ring, kTestRing, &rstate, &seq, 1u, "awdl0", chunk, SHENG_AWDL_IOUC_MAX_PAYLOAD + 1u, 0ULL, 0ULL) == 0);
  }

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
            str(src), str(ROOT / "package/WifiAwdl.cpp"), "-o", str(exe),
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

    awdl_core_src = (ROOT / "package/WifiAwdlCore.h").read_text()
    for enum_name, enum_val in (
        ("SHENG_AWDL_OPER_MODE_AUTO", "0u"),
        ("SHENG_AWDL_OPER_MODE_MANUAL", "1u"),
        ("SHENG_AWDL_OPER_MODE_SUSPENDED", "2u"),
    ):
        if not re.search(rf"\b{enum_name}\s*=\s*{enum_val}\b", awdl_core_src):
            raise SystemExit(f"FAIL: WifiAwdlCore.h must define {enum_name} = {enum_val}")
    if "mode != 0u" in awdl_core_src:
        raise SystemExit("FAIL: WifiAwdlCore.h must not treat non-zero AWDL_OPER_MODE (2=SUSPENDED) as active")

    awdl_src = (ROOT / "package/WifiAwdl.cpp").read_text()
    tap_pos = awdl_src.find("bpf_tap_in(ifp, DLT_EN10MB, m, nullptr, 0);")
    adj_pos = awdl_src.find("mbuf_adj(m, 14);")
    if "#include <net/bpf.h>" not in awdl_src or tap_pos < 0 or adj_pos < 0 or tap_pos >= adj_pos:
        raise SystemExit("FAIL: WifiAwdl.cpp must include <net/bpf.h> and call bpf_tap_in before mbuf_adj(m, 14)")
    if "ifnet_stat_increment_in(ifp, 1," not in awdl_src:
        raise SystemExit("FAIL: WifiAwdl.cpp must increment RX ifnet stats on successful ifnet_input")
    if "nw_wifi_bss_count()" not in awdl_src:
        raise SystemExit("FAIL: WifiAwdl.cpp opsCountryGet must inspect 802.11d Country IEs from cached BSSes")
    if "sheng_ethernet_awdl_post_event(code, payload, length);" not in awdl_src:
        raise SystemExit("FAIL: WifiAwdl.cpp postAwdlEvent must push events to the awdl0 IOUC event pipe")
    for ctrl_const in (
        "SHENG_A80211_AWDL_SYNC_ENABLED",
        "SHENG_A80211_AWDL_SERVICES",
        "SHENG_A80211_AWDL_OPER_MODE",
        "SHENG_A80211_AWDL_TX_ACTION",
        "SHENG_A80211_AWDL_SERVICE_PARAMS",
    ):
        if ctrl_const not in awdl_src:
            raise SystemExit(f"FAIL: WifiAwdl.cpp must log key AWDL control SET {ctrl_const}")
    state_match = re.search(r"void onAwdlStateChanged\([^)]*\)\s*\{.*?\n\}", awdl_src, re.S)
    if not state_match:
        raise SystemExit("FAIL: WifiAwdl.cpp missing onAwdlStateChanged()")
    state_body = state_match.group(0)
    for field in ("enabled", "is_master", "peers", "tx_psf", "rx_psf", "tx_mif", "rx_mif", "tx_data", "rx_data"):
        if f"{field}=%u" not in state_body:
            raise SystemExit(f"FAIL: WifiAwdl.cpp onAwdlStateChanged must log {field}")
    for forbidden_mac in ("self_mac", "master_mac", "sync_mac", "peers["):
        if forbidden_mac in state_body:
            raise SystemExit(f"FAIL: WifiAwdl.cpp onAwdlStateChanged must not log MAC field {forbidden_mac}")

    eth_src = (ROOT / "package/ShengEthernet.cpp").read_text()
    if "#include <net/kpi_interface.h>" not in eth_src:
        raise SystemExit("FAIL: ShengEthernet.cpp must include <net/kpi_interface.h>")
    expected_eflags = {
        "kShengIfefLocalnetPrivate": "0x00020000u",
        "kShengIfefIpv6Nd6Alt": "0x00040000u",
        "kShengIfefRestrictedRecv": "0x00080000u",
        "kShengIfefAwdl": "0x00100000u",
        "kShengIfefNoAckPri": "0x00200000u",
    }
    for const_name, const_val in expected_eflags.items():
        if not re.search(rf"\b{const_name}\s*=\s*{re.escape(const_val)}\b", eth_src):
            raise SystemExit(f"FAIL: ShengEthernet.cpp must define {const_name} = {const_val}")
    if "IFEF_SKYWALK_NATIVE" in eth_src or "IFEF_TXSTART" in eth_src:
        raise SystemExit("FAIL: ShengEthernet.cpp must not set IFEF_SKYWALK_NATIVE or IFEF_TXSTART")
    attach_match = re.search(
        r"IOReturn attachToDataLinkLayer\([^)]*\)\s*override\s*\{.*?\n    \}",
        eth_src,
        re.S,
    )
    if not attach_match:
        raise SystemExit("FAIL: ShengEthernet.cpp missing ShengWifiInterface::attachToDataLinkLayer()")
    attach_body = attach_match.group(0)
    if "if (isAwdl)" not in attach_body or "getIfnet()" not in attach_body or "ifnet_set_eflags(" not in attach_body:
        raise SystemExit("FAIL: attachToDataLinkLayer must call ifnet_set_eflags(getIfnet(), ...) when isAwdl")
    for const_name in expected_eflags:
        if const_name not in attach_body:
            raise SystemExit(f"FAIL: attachToDataLinkLayer must include {const_name} in AWDL eflags")
    if re.search(r"0x0*4000000|0x0*80\b", attach_body):
        raise SystemExit("FAIL: attachToDataLinkLayer must not set IFEF_SKYWALK_NATIVE or IFEF_TXSTART bits")
    if '"IO80211VirtualInterfaceRole", "AirLink"' not in eth_src:
        raise SystemExit('FAIL: ShengEthernet.cpp must set IO80211VirtualInterfaceRole = "AirLink" on awdl0')
    if '"IO80211InterfaceRole", "AWDL"' in eth_src:
        raise SystemExit('FAIL: ShengEthernet.cpp must not set IO80211InterfaceRole on awdl0')
    if "!isAwdl && gAwdlEnabled" not in eth_src:
        raise SystemExit("FAIL: ShengEthernet.cpp must gate en0 AWDL caps/VIF hooks strictly on gAwdlEnabled (awdl=1)")
    if "setSelectedMedium(medium)" not in eth_src:
        raise SystemExit("FAIL: ShengEthernet.cpp must call setSelectedMedium(medium) so SIOCGIFMEDIA reports IFM_IEEE80211")
    if "case 5: return answerByte(args, isAwdl ? 1 : 0);" not in eth_src:
        raise SystemExit("FAIL: ShengEthernet.cpp selector 5 must enable IOUC event pipe on awdl0 only")
    if "clientMemoryForType(" not in eth_src or "sheng_ethernet_awdl_post_event(" not in eth_src:
        raise SystemExit("FAIL: ShengEthernet.cpp must implement clientMemoryForType and sheng_ethernet_awdl_post_event")
    if "SHENG_A80211_IOC_GATEWAY_ADDRESS" not in eth_src:
        raise SystemExit("FAIL: ShengEthernet.cpp must accept APPLE80211_IOC_GATEWAY_ADDRESS (450) SET on en0 when awdl=1")
    if re.search(r"\bvirtual\b", eth_src):
        raise SystemExit("FAIL: ShengEthernet.cpp must not declare new virtual methods (vtable ABI lock)")
    print("PASS: WifiAwdl.cpp & ShengEthernet.cpp static invariants check")


if __name__ == "__main__":
    main()
