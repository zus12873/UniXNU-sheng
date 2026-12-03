/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/* Clean-room Apple80211 AWDL IOCTL dispatcher, MAC derivation, and synchronous
 * sleep-quiesce logic for macOS awdl0. Plain C/C++ types only so both the
 * kernel (WifiAwdl.cpp / ShengEthernet.cpp) and host ASan/UBSan tests compile
 * and exercise the exact same code. */
#ifndef SHENG_WIFI_AWDL_CORE_H
#define SHENG_WIFI_AWDL_CORE_H

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "nw_abi.h"
#include "WifiScan.h"
#include "WifiScanResult.h"
#include "WifiLink.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Fixed Apple AWDL BSSID: 00:25:00:FF:94:73 */
static const uint8_t kShengAwdlBssid[6] = { 0x00u, 0x25u, 0x00u, 0xffu, 0x94u, 0x73u };

/* Shared Apple80211 request codes relevant to awdl0. */
enum {
  SHENG_A80211_CHANNEL              = 4,
  SHENG_A80211_CARD_CAPS            = 12,
  SHENG_A80211_STATE                = 13,
  SHENG_A80211_PHY_MODE             = 14,
  SHENG_A80211_OP_MODE              = 15,
  SHENG_A80211_POWER                = 19,
  SHENG_A80211_SUPPORTED_CHANNELS   = 27,
  SHENG_A80211_DRIVER_VERSION       = 43,
  SHENG_A80211_HARDWARE_VERSION     = 44,
  SHENG_A80211_COUNTRY_CODE         = 51,
  SHENG_A80211_AWDL_ELECTION_ID     = 115,
  SHENG_A80211_AWDL_ELECTION_METRIC = 116,
  SHENG_A80211_AWDL_SYNC_ENABLED    = 118,
  SHENG_A80211_AWDL_SYNC_TEMPLATE   = 119,
  SHENG_A80211_AWDL_HT_CAP          = 120,
  SHENG_A80211_AWDL_BSSID           = 122,
  SHENG_A80211_AWDL_OPER_MODE       = 123,
  SHENG_A80211_AWDL_STRATEGY        = 124,
  SHENG_A80211_AWDL_SYNC_CHANSEQ    = 125,
  SHENG_A80211_AWDL_MASTER_CHAN     = 126,
  SHENG_A80211_AWDL_SEC_MASTER_CHAN = 127,
  SHENG_A80211_AWDL_SOCIAL_SLOTS    = 128,
  SHENG_A80211_AWDL_PEER_TRAFFIC    = 131,
  SHENG_A80211_AWDL_ELECTION_PARAMS = 132,
  SHENG_A80211_AWDL_STATISTICS      = 133,
  SHENG_A80211_AWDL_SERVICES        = 134,
  SHENG_A80211_AWDL_PREF_CHANNELS   = 135,
  SHENG_A80211_AWDL_SYNC_PARAMS     = 136,
  SHENG_A80211_AWDL_SYNC_STATE      = 137,
  SHENG_A80211_AWDL_PEER_DB         = 139,
  SHENG_A80211_AWDL_BTLE_STATE      = 147,
  SHENG_A80211_AWDL_DEV_CAPS        = 161,
  SHENG_A80211_AWDL_AF_TX_MODE      = 175,
  SHENG_A80211_AWDL_OOB_REQ         = 186,
  SHENG_A80211_HW_SUPPORTED_CHANS   = 254,
  SHENG_A80211_NAN_MIN              = 230,
  SHENG_A80211_NAN_MAX              = 249,
};

/* Apple80211 event codes posted on KEV class 6 / subclass 1 for "awdl0". */
enum {
  SHENG_A80211_EV_POWER_CHANGED    = 1,
  SHENG_A80211_EV_LINK_CHANGED     = 4,
  SHENG_A80211_EV_DRIVER_AVAILABLE = 51,
  SHENG_A80211_EV_AWDL_SYNC_STATE  = 55,
};

/* Identical derivation rule to Ath12kWifi nw_p2p_derive_mac(primary_mac, 1, out_mac):
 * guarantees a valid locally-administered unicast MAC distinct from primary en0. */
static inline void sheng_awdl_derive_mac(const uint8_t primary_mac[6], uint8_t out_mac[6]) {
  memcpy(out_mac, primary_mac, 6u);
  out_mac[0] = (uint8_t)(((primary_mac[0] ^ 0x04u) & 0xfcu) | 0x02u);
}

static inline uint16_t sheng_awdl_chan_to_freq_mhz(uint8_t ch) {
  if (ch >= 1u && ch <= 11u) return (uint16_t)(2407u + (uint16_t)ch * 5u);
  if (ch == 36u || ch == 40u || ch == 44u || ch == 48u ||
      ch == 149u || ch == 153u || ch == 157u || ch == 161u || ch == 165u) {
    return (uint16_t)(5000u + (uint16_t)ch * 5u);
  }
  return 0u;
}

struct sheng_awdl_ioctl_state {
  uint8_t mac[6];
  uint8_t power_on;
  uint8_t sleeping;
  uint8_t sync_enabled;
  uint8_t btle_state;
  uint32_t oper_mode;
  uint32_t election_id;
  uint32_t election_metric;
  uint32_t strategy;
  uint32_t master_chan;
  uint32_t sec_master_chan;
  uint32_t social_slots;
  uint32_t af_tx_mode;
  uint32_t sleep_acks;
  uint32_t nan_rejects;
  uint32_t unknown_ioctls;
  uint16_t sync_template_len;
  uint8_t sync_template[256];
};

struct sheng_awdl_ops {
  void *ctx;
  int (*configure)(void *ctx, int enable, uint32_t oper_mode, const uint8_t *mac);
  int (*set_chanseq)(void *ctx, const uint16_t *freqs_mhz, size_t count);
  void (*status_get)(void *ctx, struct nw_wifi_awdl_status *out);
  void (*country_get)(void *ctx, char cc[3]);
  void (*sleep_quiesce)(void *ctx);
  void (*post_event)(void *ctx, uint32_t code, const void *payload, size_t len);
  void (*set_link)(void *ctx, int up);
  void (*wake_worker)(void *ctx);
};

/* Error numbers passed by caller so host (Darwin/Linux) and XNU stay ABI-exact. */
struct sheng_awdl_errnos {
  int err_inval;
  int err_opnotsupp;
};

static inline void sheng_awdl_state_init(struct sheng_awdl_ioctl_state *st, const uint8_t primary_mac[6]) {
  memset(st, 0, sizeof(*st));
  sheng_awdl_derive_mac(primary_mac, st->mac);
  st->power_on = 1u;
  st->sleeping = 0u;
  st->sync_enabled = 0u;
  st->oper_mode = 0u;
  st->election_id = 0u;
  st->election_metric = 60u;
  st->master_chan = 44u;
  st->sec_master_chan = 149u;
  st->social_slots = 1u;
}

/* Immediate synchronous sleep quiesce (< 1 ms): tears down AWDL schedule/ROC,
 * drops link, and posts kEvPowerChanged + APPLE80211_M_DRIVER_AVAILABLE. */
static inline void sheng_awdl_handle_sleep(struct sheng_awdl_ioctl_state *st,
                                           const struct sheng_awdl_ops *ops) {
  if (!st || !ops) return;
  st->sleeping = 1u;
  st->power_on = 0u;
  st->sync_enabled = 0u;
  st->oper_mode = 0u;
  st->sleep_acks++;
  if (ops->sleep_quiesce) ops->sleep_quiesce(ops->ctx);
  if (ops->wake_worker) ops->wake_worker(ops->ctx);
  if (ops->set_link) ops->set_link(ops->ctx, 0);
  if (ops->post_event) {
    uint32_t avail = 0u;
    ops->post_event(ops->ctx, SHENG_A80211_EV_POWER_CHANGED, NULL, 0u);
    ops->post_event(ops->ctx, SHENG_A80211_EV_DRIVER_AVAILABLE, &avail, sizeof(avail));
  }
}

static inline void sheng_awdl_handle_wake(struct sheng_awdl_ioctl_state *st,
                                          const struct sheng_awdl_ops *ops) {
  if (!st || !ops) return;
  st->sleeping = 0u;
  if (ops->post_event) {
    uint32_t avail = 1u;
    ops->post_event(ops->ctx, SHENG_A80211_EV_DRIVER_AVAILABLE, &avail, sizeof(avail));
  }
}

/* Kernel-buffer Apple80211 AWDL request handler.
 * Caller copies user buffers in/out around this pure function. */
static inline int sheng_awdl_handle_ioctl(struct sheng_awdl_ioctl_state *st,
                                          const struct sheng_awdl_ops *ops,
                                          const struct sheng_awdl_errnos *err,
                                          int is_set, int32_t req_type,
                                          int32_t *req_val, uint32_t *req_len,
                                          uint8_t *buf, uint32_t buf_cap) {
  if (!st || !ops || !err || !req_val || !req_len) return 22;

  /* Cleanly decline NAN queries (not advertised on WCN7850 M-C2) so wifip2pd
   * stays on pure software AWDL without retry storms. */
  if (req_type >= SHENG_A80211_NAN_MIN && req_type <= SHENG_A80211_NAN_MAX) {
    st->nan_rejects++;
    return err->err_opnotsupp;
  }

  struct nw_wifi_awdl_status hw;
  memset(&hw, 0, sizeof(hw));
  if (ops->status_get) ops->status_get(ops->ctx, &hw);

  uint32_t len = *req_len;
  if (len > buf_cap) len = buf_cap;

  if (is_set) {
    switch (req_type) {
    case SHENG_A80211_POWER: {
      uint32_t on = (*req_val != 0) ? 1u : 0u;
      if (buf && len >= 12u) {
        uint32_t w2 = 0;
        memcpy(&w2, buf + 8, 4);
        on = (w2 != 0) ? 1u : 0u;
      }
      if (!on) {
        sheng_awdl_handle_sleep(st, ops);
        return 0;
      }
      st->sleeping = 0u;
      st->power_on = 1u;
      if (ops->post_event) {
        uint32_t avail = 1u;
        ops->post_event(ops->ctx, SHENG_A80211_EV_POWER_CHANGED, NULL, 0u);
        ops->post_event(ops->ctx, SHENG_A80211_EV_DRIVER_AVAILABLE, &avail, sizeof(avail));
      }
      return 0;
    }
    case SHENG_A80211_AWDL_OPER_MODE: {
      uint32_t mode = (uint32_t)(*req_val);
      if (buf && len >= 8u) {
        memcpy(&mode, buf + 4, 4);
      } else if (buf && len >= 4u) {
        memcpy(&mode, buf, 4);
      }
      st->oper_mode = mode;
      int en = (st->power_on && !st->sleeping && mode != 0u) ? 1 : 0;
      st->sync_enabled = (uint8_t)en;
      if (ops->configure) ops->configure(ops->ctx, en, mode, st->mac);
      if (ops->wake_worker) ops->wake_worker(ops->ctx);
      if (ops->set_link) ops->set_link(ops->ctx, en);
      if (ops->post_event) {
        uint32_t ev = (uint32_t)en;
        ops->post_event(ops->ctx, SHENG_A80211_EV_AWDL_SYNC_STATE, &ev, sizeof(ev));
      }
      return 0;
    }
    case SHENG_A80211_AWDL_SYNC_ENABLED: {
      uint32_t en = (*req_val != 0) ? 1u : 0u;
      if (buf && len >= 8u) memcpy(&en, buf + 4, 4);
      else if (buf && len >= 4u) memcpy(&en, buf, 4);
      en = (en != 0u && st->power_on && !st->sleeping) ? 1u : 0u;
      st->sync_enabled = (uint8_t)en;
      if (en && st->oper_mode == 0u) st->oper_mode = 1u;
      if (!en) st->oper_mode = 0u;
      if (ops->configure) ops->configure(ops->ctx, (int)en, st->oper_mode, st->mac);
      if (ops->wake_worker) ops->wake_worker(ops->ctx);
      if (ops->set_link) ops->set_link(ops->ctx, (int)en);
      return 0;
    }
    case SHENG_A80211_AWDL_SYNC_CHANSEQ: {
      /* Accept either 16 raw channel bytes or {version(4), count(4), step(1), ...} */
      if (!buf || len < 4u) return err->err_inval;
      uint16_t freqs[16];
      size_t count = 0;
      if (len >= 16u && len < 24u) {
        for (size_t i = 0; i < 16u; i++) freqs[i] = sheng_awdl_chan_to_freq_mhz(buf[i]);
        count = 16u;
      } else if (len >= 24u) {
        uint32_t c = 0;
        memcpy(&c, buf + 4, 4);
        if (c == 0u || c > 16u) c = 16u;
        for (size_t i = 0; i < c && (8u + i) < len; i++) {
          freqs[i] = sheng_awdl_chan_to_freq_mhz(buf[8u + i]);
        }
        count = c;
      } else {
        for (size_t i = 0; i < len; i++) freqs[i] = sheng_awdl_chan_to_freq_mhz(buf[i]);
        count = len;
      }
      if (count > 0 && ops->set_chanseq) {
        int rc = ops->set_chanseq(ops->ctx, freqs, count);
        if (rc < 0) return err->err_inval;
        if (ops->wake_worker) ops->wake_worker(ops->ctx);
      }
      return 0;
    }
    case SHENG_A80211_AWDL_ELECTION_ID:
      st->election_id = (uint32_t)(*req_val);
      if (buf && len >= 8u) memcpy(&st->election_id, buf + 4, 4);
      return 0;
    case SHENG_A80211_AWDL_ELECTION_METRIC:
      st->election_metric = (uint32_t)(*req_val);
      if (buf && len >= 8u) memcpy(&st->election_metric, buf + 4, 4);
      return 0;
    case SHENG_A80211_AWDL_STRATEGY:
      st->strategy = (uint32_t)(*req_val);
      if (buf && len >= 8u) memcpy(&st->strategy, buf + 4, 4);
      return 0;
    case SHENG_A80211_AWDL_MASTER_CHAN:
      st->master_chan = (uint32_t)(*req_val);
      if (buf && len >= 8u) memcpy(&st->master_chan, buf + 4, 4);
      return 0;
    case SHENG_A80211_AWDL_SEC_MASTER_CHAN:
      st->sec_master_chan = (uint32_t)(*req_val);
      if (buf && len >= 8u) memcpy(&st->sec_master_chan, buf + 4, 4);
      return 0;
    case SHENG_A80211_AWDL_SOCIAL_SLOTS:
      st->social_slots = (uint32_t)(*req_val);
      if (buf && len >= 8u) memcpy(&st->social_slots, buf + 4, 4);
      return 0;
    case SHENG_A80211_AWDL_BTLE_STATE:
      st->btle_state = (uint8_t)((*req_val != 0) ? 1u : 0u);
      if (buf && len >= 8u) { uint32_t v = 0; memcpy(&v, buf + 4, 4); st->btle_state = (uint8_t)(v != 0); }
      return 0;
    case SHENG_A80211_AWDL_AF_TX_MODE:
      st->af_tx_mode = (uint32_t)(*req_val);
      if (buf && len >= 8u) memcpy(&st->af_tx_mode, buf + 4, 4);
      return 0;
    case SHENG_A80211_AWDL_SYNC_TEMPLATE:
      if (buf && len > 0) {
        size_t take = len < sizeof(st->sync_template) ? len : sizeof(st->sync_template);
        memcpy(st->sync_template, buf, take);
        st->sync_template_len = (uint16_t)take;
      }
      return 0;
    case SHENG_A80211_AWDL_ELECTION_PARAMS:
    case SHENG_A80211_AWDL_SYNC_PARAMS:
    case SHENG_A80211_AWDL_SERVICES:
    case SHENG_A80211_AWDL_PEER_TRAFFIC:
    case SHENG_A80211_AWDL_OOB_REQ:
    case SHENG_A80211_CHANNEL:
      return 0;
    default:
      st->unknown_ioctls++;
      return err->err_opnotsupp;
    }
  }

  /* ---- GET requests ---- */
  switch (req_type) {
  case SHENG_A80211_POWER: {
    uint32_t w[6] = { 1u, 1u, (uint32_t)(st->power_on && !st->sleeping ? 1u : 0u), 0u, 0u, 0u };
    if (!buf || len == 0) { *req_val = (int32_t)w[2]; return 0; }
    uint32_t n = len < sizeof(w) ? len : (uint32_t)sizeof(w);
    memcpy(buf, w, n);
    *req_len = n;
    return 0;
  }
  case SHENG_A80211_STATE: {
    uint32_t v = (st->power_on && !st->sleeping && (st->sync_enabled || hw.enabled)) ? 4u : 0u;
    if (!buf || len == 0) { *req_val = (int32_t)v; return 0; }
    uint32_t w[2] = { 1u, v };
    uint32_t n = len < sizeof(w) ? len : (uint32_t)sizeof(w);
    memcpy(buf, w, n);
    *req_len = n;
    return 0;
  }
  case SHENG_A80211_OP_MODE: {
    /* 0x80 = APPLE80211_M_AWDL */
    uint32_t v = 0x80u;
    if (!buf || len == 0) { *req_val = (int32_t)v; return 0; }
    uint32_t w[2] = { 1u, v };
    uint32_t n = len < sizeof(w) ? len : (uint32_t)sizeof(w);
    memcpy(buf, w, n);
    *req_len = n;
    return 0;
  }
  case SHENG_A80211_PHY_MODE: {
    uint32_t w[3] = { 1u, SHENG_APPLE80211_SUPPORTED_MODES, 0x10u }; /* 11n/ac capable */
    if (!buf || len == 0) { *req_val = (int32_t)w[2]; return 0; }
    uint32_t n = len < sizeof(w) ? len : (uint32_t)sizeof(w);
    memcpy(buf, w, n);
    *req_len = n;
    return 0;
  }
  case SHENG_A80211_CARD_CAPS: {
    if (!buf || len == 0) return err->err_inval;
    uint8_t caps[SHENG_WIFI_CAPS_BYTES];
    sheng_wifi_caps_fill(caps);
    /* Advertise APPLE80211_CAP_AWDL (bit 66 -> byte 8, bit 2) alongside base Wi-Fi caps. */
    caps[66u / 8u] |= (uint8_t)(1u << (66u % 8u));
    uint32_t n = len < SHENG_WIFI_CAPS_BYTES ? len : SHENG_WIFI_CAPS_BYTES;
    memcpy(buf, caps, n);
    *req_len = SHENG_WIFI_CAPS_BYTES;
    return 0;
  }
  case SHENG_A80211_CHANNEL: {
    if (!buf || len < 16u) return err->err_inval;
    uint32_t freq = hw.current_freq_mhz ? hw.current_freq_mhz : sheng_awdl_chan_to_freq_mhz((uint8_t)st->master_chan);
    if (!freq) freq = 5220u;
    uint32_t ver = 1u;
    struct sheng_wifi_channel ch;
    ch.version = 1u;
    ch.channel = sheng_wifi_channel_number(freq);
    ch.flags = sheng_wifi_channel_flags(freq, NW_BW_20);
    memcpy(buf, &ver, 4);
    memcpy(buf + 4, &ch, sizeof(ch));
    *req_len = 16u;
    return 0;
  }
  case SHENG_A80211_SUPPORTED_CHANNELS:
  case SHENG_A80211_HW_SUPPORTED_CHANS: {
    if (!buf || len < 8u) return err->err_inval;
    static const uint16_t kAwdlFreqs[] = { 2437u, 5180u, 5200u, 5220u, 5240u, 5745u, 5765u, 5785u, 5805u, 5825u };
    uint32_t max_entries = (len - 8u) / (uint32_t)sizeof(struct sheng_wifi_channel);
    uint32_t count = (uint32_t)(sizeof(kAwdlFreqs) / sizeof(kAwdlFreqs[0]));
    if (count > max_entries) count = max_entries;
    uint32_t hdr[2] = { 1u, count };
    memcpy(buf, hdr, 8);
    for (uint32_t i = 0; i < count; i++) {
      struct sheng_wifi_channel ch;
      ch.version = 1u;
      ch.channel = sheng_wifi_channel_number(kAwdlFreqs[i]);
      ch.flags = sheng_wifi_channel_flags(kAwdlFreqs[i], NW_BW_20) | SHENG_APPLE80211_C_FLAG_ACTIVE;
      memcpy(buf + 8u + i * sizeof(ch), &ch, sizeof(ch));
    }
    *req_len = 8u + count * (uint32_t)sizeof(struct sheng_wifi_channel);
    return 0;
  }
  case SHENG_A80211_DRIVER_VERSION:
  case SHENG_A80211_HARDWARE_VERSION: {
    if (!buf || len == 0) return err->err_inval;
    const char *s = (req_type == SHENG_A80211_DRIVER_VERSION) ? "nativewifi-awdl 1" : "WCN7850";
    size_t slen = strlen(s) + 1u;
    memset(buf, 0, len);
    size_t copy = slen < len ? slen : len - 1u;
    memcpy(buf, s, copy);
    *req_len = (uint32_t)slen;
    return 0;
  }
  case SHENG_A80211_COUNTRY_CODE: {
    if (!buf || len < 2u) return err->err_inval;
    char cc[3] = { 'X', 'X', 0 };
    if (ops->country_get) ops->country_get(ops->ctx, cc);
    uint32_t n = len < 3u ? len : 3u;
    memcpy(buf, cc, n);
    *req_len = 3u;
    return 0;
  }
  case SHENG_A80211_AWDL_BSSID: {
    if (!buf || len < 6u) return err->err_inval;
    memcpy(buf, kShengAwdlBssid, 6u);
    *req_len = 6u;
    return 0;
  }
  case SHENG_A80211_AWDL_OPER_MODE: {
    uint32_t v = hw.enabled ? hw.oper_mode : st->oper_mode;
    if (!buf || len == 0) { *req_val = (int32_t)v; return 0; }
    uint32_t w[2] = { 1u, v };
    uint32_t n = len < sizeof(w) ? len : (uint32_t)sizeof(w);
    memcpy(buf, w, n);
    *req_len = n;
    return 0;
  }
  case SHENG_A80211_AWDL_SYNC_ENABLED: {
    uint32_t v = (hw.enabled || st->sync_enabled) ? 1u : 0u;
    if (!buf || len == 0) { *req_val = (int32_t)v; return 0; }
    uint32_t w[2] = { 1u, v };
    uint32_t n = len < sizeof(w) ? len : (uint32_t)sizeof(w);
    memcpy(buf, w, n);
    *req_len = n;
    return 0;
  }
  case SHENG_A80211_AWDL_SYNC_STATE: {
    uint32_t v = 0u;
    if (hw.enabled) v = hw.is_master ? 2u : 1u;
    else if (st->sync_enabled) v = 2u;
    if (!buf || len == 0) { *req_val = (int32_t)v; return 0; }
    uint32_t w[2] = { 1u, v };
    uint32_t n = len < sizeof(w) ? len : (uint32_t)sizeof(w);
    memcpy(buf, w, n);
    *req_len = n;
    return 0;
  }
  case SHENG_A80211_AWDL_ELECTION_ID:
  case SHENG_A80211_AWDL_ELECTION_METRIC:
  case SHENG_A80211_AWDL_STRATEGY:
  case SHENG_A80211_AWDL_MASTER_CHAN:
  case SHENG_A80211_AWDL_SEC_MASTER_CHAN:
  case SHENG_A80211_AWDL_SOCIAL_SLOTS:
  case SHENG_A80211_AWDL_BTLE_STATE:
  case SHENG_A80211_AWDL_AF_TX_MODE:
  case SHENG_A80211_AWDL_DEV_CAPS: {
    uint32_t v = 0u;
    if (req_type == SHENG_A80211_AWDL_ELECTION_ID) v = st->election_id;
    else if (req_type == SHENG_A80211_AWDL_ELECTION_METRIC) v = hw.self_metric ? hw.self_metric : st->election_metric;
    else if (req_type == SHENG_A80211_AWDL_STRATEGY) v = st->strategy;
    else if (req_type == SHENG_A80211_AWDL_MASTER_CHAN) v = st->master_chan;
    else if (req_type == SHENG_A80211_AWDL_SEC_MASTER_CHAN) v = st->sec_master_chan;
    else if (req_type == SHENG_A80211_AWDL_SOCIAL_SLOTS) v = st->social_slots;
    else if (req_type == SHENG_A80211_AWDL_BTLE_STATE) v = st->btle_state;
    else if (req_type == SHENG_A80211_AWDL_AF_TX_MODE) v = st->af_tx_mode;
    else if (req_type == SHENG_A80211_AWDL_DEV_CAPS) v = 0x00000001u; /* Basic AWDL */
    if (!buf || len == 0) { *req_val = (int32_t)v; return 0; }
    uint32_t w[2] = { 1u, v };
    uint32_t n = len < sizeof(w) ? len : (uint32_t)sizeof(w);
    memcpy(buf, w, n);
    *req_len = n;
    return 0;
  }
  case SHENG_A80211_AWDL_SYNC_CHANSEQ: {
    if (!buf || len < 24u) return err->err_inval;
    uint32_t hdr[2] = { 1u, 16u };
    memcpy(buf, hdr, 8);
    memcpy(buf + 8, hw.chanseq, 16);
    *req_len = 24u;
    return 0;
  }
  case SHENG_A80211_AWDL_ELECTION_PARAMS: {
    if (!buf || len < 32u) return err->err_inval;
    memset(buf, 0, len < 48u ? len : 48u);
    uint32_t w[6] = {
      1u, (uint32_t)hw.dist_to_master, hw.master_counter,
      hw.self_metric ? hw.self_metric : st->election_metric,
      hw.master_metric ? hw.master_metric : st->election_metric,
      (uint32_t)hw.is_master,
    };
    memcpy(buf, w, sizeof(w));
    memcpy(buf + 24, hw.enabled ? hw.master_mac : st->mac, 6);
    *req_len = 32u;
    return 0;
  }
  case SHENG_A80211_AWDL_SYNC_PARAMS: {
    if (!buf || len < 20u) return err->err_inval;
    uint32_t w[5] = { 1u, 16u /* AW period TU */, 4u /* presence mode */, st->master_chan, st->sec_master_chan };
    memcpy(buf, w, sizeof(w));
    *req_len = sizeof(w);
    return 0;
  }
  case SHENG_A80211_AWDL_STATISTICS: {
    if (!buf || len < 32u) return err->err_inval;
    uint32_t w[8] = { 1u, hw.tx_psf, hw.tx_mif, hw.rx_psf, hw.rx_mif, hw.tx_data, hw.rx_data, hw.rx_dropped };
    memcpy(buf, w, sizeof(w));
    *req_len = sizeof(w);
    return 0;
  }
  case SHENG_A80211_AWDL_PEER_DB: {
    if (!buf || len < 8u) return err->err_inval;
    uint32_t hdr[2] = { 1u, hw.peer_count };
    memcpy(buf, hdr, 8);
    uint32_t avail = (len - 8u) / 16u;
    uint32_t n = hw.peer_count < avail ? hw.peer_count : avail;
    for (uint32_t i = 0; i < n; i++) {
      uint8_t *dst = buf + 8u + i * 16u;
      memset(dst, 0, 16u);
      memcpy(dst, hw.peers[i].mac, 6);
      dst[6] = (uint8_t)hw.peers[i].rssi_dbm;
      dst[7] = hw.peers[i].version;
      uint32_t freq = hw.peers[i].last_freq_mhz;
      uint32_t age = hw.peers[i].age_ms;
      memcpy(dst + 8, &freq, 4);
      memcpy(dst + 12, &age, 4);
    }
    *req_len = 8u + n * 16u;
    return 0;
  }
  case SHENG_A80211_AWDL_PREF_CHANNELS: {
    if (!buf || len < 16u) return err->err_inval;
    uint32_t w[4] = { 1u, 2u, st->master_chan, st->sec_master_chan };
    memcpy(buf, w, sizeof(w));
    *req_len = sizeof(w);
    return 0;
  }
  case SHENG_A80211_AWDL_HT_CAP: {
    if (!buf || len < 16u) return err->err_inval;
    uint32_t w[4] = { 1u, 0x016eu, 0x17u, 0x0000ffffu };
    memcpy(buf, w, sizeof(w));
    *req_len = sizeof(w);
    return 0;
  }
  case SHENG_A80211_AWDL_SYNC_TEMPLATE: {
    if (!buf || len == 0) return err->err_inval;
    uint32_t n = st->sync_template_len < len ? st->sync_template_len : len;
    if (n > 0) memcpy(buf, st->sync_template, n);
    *req_len = st->sync_template_len;
    return 0;
  }
  case SHENG_A80211_AWDL_SERVICES: {
    if (!buf || len < 8u) return err->err_inval;
    uint32_t w[2] = { 1u, 0u };
    memcpy(buf, w, sizeof(w));
    *req_len = sizeof(w);
    return 0;
  }
  default:
    st->unknown_ioctls++;
    return err->err_opnotsupp;
  }
}

#ifdef __cplusplus
}
#endif

#endif /* SHENG_WIFI_AWDL_CORE_H */
