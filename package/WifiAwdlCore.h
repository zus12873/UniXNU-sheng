/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/* Clean-room Apple80211 AWDL IOCTL dispatcher, MAC derivation, CN/global social
 * channel policy, and synchronous sleep-quiesce logic for macOS 27 awdl0.
 * Plain C/C++ types only so both the kernel (WifiAwdl.cpp) and host ASan/UBSan
 * tests compile and exercise the exact same code. */
#ifndef SHENG_WIFI_AWDL_CORE_H
#define SHENG_WIFI_AWDL_CORE_H

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "nw_abi.h"
#include "WifiScan.h"
#include "WifiScanResult.h"
#include "WifiLink.h"
#include "WifiAwdlIoucRing.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Fixed Apple AWDL BSSID: 00:25:00:FF:94:73 */
static const uint8_t kShengAwdlBssid[6] = { 0x00u, 0x25u, 0x00u, 0xffu, 0x94u, 0x73u };

/* macOS 27 (Darwin 26 / CoreWiFi + wifip2pd) wire sizes & capability bits. */
#define SHENG_AWDL_CAPS_BYTES              23u
#define SHENG_AWDL_CAP_AWDL_BIT            32u /* byte 4 bit 0: APPLE80211_CAP_AWDL */
#define SHENG_AWDL_CAP_NAN_BIT             72u /* byte 9 bit 0: APPLE80211_CAP_NAN (kept 0) */
#define SHENG_AWDL_VIRT_ROLE_AWDL          6u  /* APPLE80211_VIF_AWDL */
#define SHENG_AWDL_CHANSEQ_WIRE_BYTES      400u /* 0x190: apple80211_awdl_sync_channel_sequence */
#define SHENG_AWDL_ELECTION_PARAMS_BYTES   56u  /* 0x38 */
#define SHENG_AWDL_PEER_TRAFFIC_BYTES      184u /* 0xb8 */
#define SHENG_AWDL_PEER_TRAFFIC_ACTIVE_OFF 0x90u
#define SHENG_AWDL_STATISTICS_MAX_BYTES    3752u /* 0xea8 */
#define SHENG_AWDL_PEER_DB_MAX_BYTES       11872u /* 0x2e60 */

/* Shared & AWDL Apple80211 request codes verified against macOS 27 CoreWiFi/wifip2pd. */
enum {
  SHENG_A80211_SSID                      = 1,
  SHENG_A80211_CHANNEL                   = 4,
  SHENG_A80211_BSSID                     = 9,
  SHENG_A80211_CARD_CAPS                 = 12,
  SHENG_A80211_STATE                     = 13,
  SHENG_A80211_PHY_MODE                  = 14,
  SHENG_A80211_OP_MODE                   = 15,
  SHENG_A80211_RSSI                      = 16,
  SHENG_A80211_POWER                     = 19,
  SHENG_A80211_SUPPORTED_CHANNELS        = 27,
  SHENG_A80211_DRIVER_VERSION            = 43,
  SHENG_A80211_HARDWARE_VERSION          = 44,
  SHENG_A80211_COUNTRY_CODE              = 51,
  SHENG_A80211_PEER_DATA_STATS           = 79,
  SHENG_A80211_VIRTUAL_IF_CREATE         = 94,
  SHENG_A80211_VIRTUAL_IF_DELETE         = 95,
  SHENG_A80211_VIRTUAL_IF_ROLE           = 96,
  SHENG_A80211_VIRTUAL_IF_PARENT         = 97,

  SHENG_A80211_AWDL_SYNC_PARAMS          = 116, /* 0x74 (24 B) */
  SHENG_A80211_AWDL_SYNC_ENABLED         = 117, /* 0x75 (12 B) */
  SHENG_A80211_AWDL_EXT_SM_PARAMS        = 118, /* 0x76 (20 B) */
  SHENG_A80211_AWDL_SYNC_TEMPLATE        = 120, /* 0x78 (var) */
  SHENG_A80211_AWDL_CONT_ELECTION        = 121, /* 0x79 (8 B) */
  SHENG_A80211_AWDL_ELECTION_ID          = 122, /* 0x7a (8 B) */
  SHENG_A80211_AWDL_GUARD_TIME           = 124, /* 0x7c (8 B) */
  SHENG_A80211_AWDL_ELECTION_METRIC      = 126, /* 0x7e (12 B) */
  SHENG_A80211_AWDL_AW_AP_ALIGN          = 127, /* 0x7f (16 B) */
  SHENG_A80211_AWDL_SYNC_CHANSEQ         = 129, /* 0x81 (400 B) */
  SHENG_A80211_AWDL_MASTER_CHAN          = 132, /* 0x84 (8 B) */
  SHENG_A80211_AWDL_SYNC_STATE           = 134, /* 0x86 (24 B) */
  SHENG_A80211_AWDL_ELECTION_RSSI_THRESH = 135, /* 0x87 (20 B) */
  SHENG_A80211_AWDL_PRESENCE_MODE        = 136, /* 0x88 (8 B) */
  SHENG_A80211_AWDL_STRATEGY             = 148, /* 0x94 (24 B) */
  SHENG_A80211_AWDL_ELECTION_PARAMS      = 155, /* 0x9b (56 B) */
  SHENG_A80211_AWDL_OOB_REQ              = 157, /* 0x9d (var) */
  SHENG_A80211_AWDL_SERVICES             = 162, /* 0xa2 (var) */
  SHENG_A80211_AWDL_SOCIAL_SLOTS         = 163, /* 0xa3 (8 B) */
  SHENG_A80211_AWDL_PEER_TRAFFIC         = 164, /* 0xa4 (184 B) */
  SHENG_A80211_AWDL_BTLE_STATE           = 202, /* 0xca (28 B) */
  SHENG_A80211_AWDL_PEER_DB              = 203, /* 0xcb (up to 11872 B) */
  SHENG_A80211_AWDL_SEC_MASTER_CHAN      = 205, /* 0xcd (8 B) */
  SHENG_A80211_CHANNELS_INFO             = 207, /* 0xcf (10016 B) */
  SHENG_A80211_AWDL_AF_TX_MODE           = 208, /* 0xd0 (8 B) */
  SHENG_A80211_AWDL_OPER_MODE            = 217, /* 0xd9 (8 B) */
  SHENG_A80211_AWDL_ENCRYPTION_TYPE      = 220, /* 0xdc (8 B) */
  SHENG_A80211_AWDL_STATISTICS           = 223, /* 0xdf (up to 3752 B) */
  SHENG_A80211_AWDL_TX_ACTION            = 229, /* 0xe5 (44 B) */
  SHENG_A80211_AWDL_SERVICE_PARAMS       = 239, /* 0xef (var) */
  SHENG_A80211_AWDL_PREF_CHANNELS        = 244, /* 0xf4 (12 B) */
  SHENG_A80211_HW_SUPPORTED_CHANS        = 254, /* 0xfe */

  SHENG_A80211_LLW_IF_CREATE             = 293, /* 0x125 (llw0 - unsupported, stays on awdl0) */
  SHENG_A80211_AWDL_REALTIME             = 323,
  SHENG_A80211_AWDL_PEER_PRESENCE        = 415,
  SHENG_A80211_AWDL_PEER_SVC_NOTIFY      = 417,
  SHENG_A80211_AWDL_PEER_PARAMS          = 419,
  SHENG_A80211_AWDL_GATEWAY_MAC          = 450,
  SHENG_A80211_AWDL_CHAN_MAP             = 466,
  SHENG_A80211_AWDL_DYNAMIC_SDB          = 558,
  SHENG_A80211_AWDL_VHT_CAP              = 570,
};

/* Apple80211 APPLE80211_IOC_AWDL_OPER_MODE (217) enum values verified against
 * macOS 27.3 IO80211AWDLPeerManager::setAwdlOperatingMode (awdlOperModeDesc)
 * and /usr/libexec/wifip2pd (suspend -> 2, resume -> 0). */
enum {
  SHENG_AWDL_OPER_MODE_AUTO      = 0u,
  SHENG_AWDL_OPER_MODE_MANUAL    = 1u,
  SHENG_AWDL_OPER_MODE_SUSPENDED = 2u,
};

/* Apple80211 event codes posted on KEV class 6 / subclass 1 for "awdl0". */
enum {
  SHENG_A80211_EV_POWER_CHANGED    = 1,
  SHENG_A80211_EV_LINK_CHANGED     = 4,
  SHENG_A80211_EV_COUNTRY_CODE     = 11,
  SHENG_A80211_EV_AWDL_SYNC_STATE  = 46, /* 0x2e */
  SHENG_A80211_EV_DRIVER_AVAILABLE = 55, /* 0x37 */
  SHENG_A80211_EV_MAC_CHANGED      = 59,
  SHENG_A80211_EV_AWDL_CHAN_SEQ    = 195,
};

/* Genuine NAN (Wi-Fi Aware) IOCTL ranges on macOS 27 (268 = NAN_ENABLED). */
static inline int sheng_awdl_is_nan_ioctl(int32_t req_type) {
  if (req_type == SHENG_A80211_LLW_IF_CREATE) return 0;
  return (req_type >= 268 && req_type <= 315) ||
         (req_type >= 364 && req_type <= 367) ||
         (req_type >= 385 && req_type <= 400);
}

/* Identical derivation rule to Ath12kWifi nw_p2p_derive_mac(primary_mac, 1, out_mac):
 * guarantees a valid locally-administered unicast MAC distinct from primary en0. */
static inline void sheng_awdl_derive_mac(const uint8_t primary_mac[6], uint8_t out_mac[6]) {
  memcpy(out_mac, primary_mac, 6u);
  out_mac[0] = (uint8_t)(((primary_mac[0] ^ 0x04u) & 0xfcu) | 0x02u);
}

static inline uint16_t sheng_awdl_chan_to_freq_mhz(uint8_t ch) {
  if (ch >= 1u && ch <= 13u) return (uint16_t)(2407u + (uint16_t)ch * 5u);
  if (ch == 36u || ch == 40u || ch == 44u || ch == 48u ||
      ch == 149u || ch == 153u || ch == 157u || ch == 161u || ch == 165u) {
    return (uint16_t)(5000u + (uint16_t)ch * 5u);
  }
  return 0u;
}

static inline int sheng_awdl_cc_is_alpha2(const char cc[3]) {
  return cc &&
         cc[0] >= 'A' && cc[0] <= 'Z' &&
         cc[1] >= 'A' && cc[1] <= 'Z';
}

static inline int sheng_awdl_cc_is_eu_jp(const char cc[3]) {
  static const char *const kEuJp[] = {
    "AT", "BE", "CH", "CZ", "DE", "DK", "ES", "EU", "FI", "FR",
    "GB", "GR", "HU", "IE", "IT", "JP", "KR", "NL", "NO", "PL",
    "PT", "RO", "SE",
  };
  if (!sheng_awdl_cc_is_alpha2(cc)) return 0;
  for (size_t i = 0; i < sizeof(kEuJp) / sizeof(kEuJp[0]); i++) {
    if (cc[0] == kEuJp[i][0] && cc[1] == kEuJp[i][1]) return 1;
  }
  return 0;
}

/* Country-aware social channel schedule matching Ath12kWifi nw_awdl_proto.c:
 * - CN: ch 6 + ch 149 (master 149, secondary 6)
 * - EU/JP: ch 6 + ch 44 (master 44, secondary 6)
 * - US/CA: ch 6 + ch 44 + ch 149 (master 44, secondary 149)
 * - XX / World default: ch 6 + ch 149 + ch 44 (master 149, secondary 6) */
static inline void sheng_awdl_country_defaults(const char cc[3],
                                               uint32_t *master_ch,
                                               uint32_t *sec_ch,
                                               uint8_t chanseq[16],
                                               uint16_t freqs_mhz[16]) {
  uint8_t seq[16];
  memset(seq, 0, sizeof(seq));
  uint32_t m = 149u;
  uint32_t s = 6u;
  if (sheng_awdl_cc_is_alpha2(cc) && cc[0] == 'C' && cc[1] == 'N') {
    m = 149u;
    s = 6u;
    seq[0] = 6u;
    seq[8] = 149u;
  } else if (sheng_awdl_cc_is_eu_jp(cc)) {
    m = 44u;
    s = 6u;
    seq[0] = 6u;
    seq[8] = 44u;
  } else if (sheng_awdl_cc_is_alpha2(cc) &&
             ((cc[0] == 'U' && cc[1] == 'S') || (cc[0] == 'C' && cc[1] == 'A'))) {
    m = 44u;
    s = 149u;
    seq[0] = 6u;
    seq[4] = 44u;
    seq[8] = 149u;
  } else {
    m = 149u;
    s = 6u;
    seq[0] = 6u;
    seq[4] = 149u;
    seq[8] = 44u;
  }
  if (master_ch) *master_ch = m;
  if (sec_ch) *sec_ch = s;
  if (chanseq) memcpy(chanseq, seq, sizeof(seq));
  if (freqs_mhz) {
    for (size_t i = 0; i < 16u; i++) freqs_mhz[i] = sheng_awdl_chan_to_freq_mhz(seq[i]);
  }
}

struct sheng_awdl_ioctl_state {
  uint8_t mac[6];
  char country_code[3];
  uint8_t country_explicit;
  uint8_t power_on;
  uint8_t sleeping;
  uint8_t sync_enabled;
  uint8_t sync_requested;
  uint8_t btle_state;
  uint8_t custom_chanseq;
  uint8_t custom_master_chan;
  uint8_t chanseq[16];
  uint32_t oper_mode;
  uint32_t election_id;
  uint32_t election_metric;
  uint32_t guard_time;
  uint32_t presence_mode;
  uint32_t strategy;
  uint32_t master_chan;
  uint32_t sec_master_chan;
  uint32_t social_slots;
  uint32_t af_tx_mode;
  uint32_t encryption_type;
  uint32_t peer_traffic_active;
  uint32_t sleep_acks;
  uint32_t nan_rejects;
  uint32_t unknown_ioctls;
  uint16_t sync_template_len;
  uint8_t sync_template[256];
  uint16_t peer_traffic_len;
  uint8_t peer_traffic_blob[SHENG_AWDL_PEER_TRAFFIC_BYTES];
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
  st->country_code[0] = 'X';
  st->country_code[1] = 'X';
  st->country_code[2] = '\0';
  st->power_on = 1u;
  st->sleeping = 0u;
  st->sync_enabled = 0u;
  st->sync_requested = 0u;
  st->oper_mode = SHENG_AWDL_OPER_MODE_AUTO;
  st->election_id = 0u;
  st->election_metric = 60u;
  st->presence_mode = 4u;
  st->social_slots = 1u;
  sheng_awdl_country_defaults(st->country_code, &st->master_chan, &st->sec_master_chan, st->chanseq, NULL);
}

/* Refresh non-explicit country code from live beacons/firmware and update default social channels. */
static inline void sheng_awdl_refresh_country(struct sheng_awdl_ioctl_state *st,
                                              const struct sheng_awdl_ops *ops,
                                              char out_cc[3]) {
  char cc[3] = { st->country_code[0], st->country_code[1], '\0' };
  if (!st->country_explicit && ops && ops->country_get) {
    char live[3] = { 'X', 'X', '\0' };
    ops->country_get(ops->ctx, live);
    if (sheng_awdl_cc_is_alpha2(live) && (live[0] != cc[0] || live[1] != cc[1])) {
      st->country_code[0] = live[0];
      st->country_code[1] = live[1];
      st->country_code[2] = '\0';
      cc[0] = live[0];
      cc[1] = live[1];
      uint32_t m = st->master_chan, s = st->sec_master_chan;
      uint8_t seq[16];
      sheng_awdl_country_defaults(cc, &m, &s, seq, NULL);
      if (!st->custom_master_chan) {
        st->master_chan = m;
        st->sec_master_chan = s;
      }
      if (!st->custom_chanseq) memcpy(st->chanseq, seq, sizeof(seq));
    }
  }
  if (!sheng_awdl_cc_is_alpha2(cc)) {
    cc[0] = 'X';
    cc[1] = 'X';
    cc[2] = '\0';
  }
  if (out_cc) {
    out_cc[0] = cc[0];
    out_cc[1] = cc[1];
    out_cc[2] = '\0';
  }
}

/* Immediate synchronous sleep quiesce (< 1 ms): tears down AWDL schedule/ROC,
 * drops link, and posts kEvPowerChanged + APPLE80211_M_DRIVER_AVAILABLE. */
static inline void sheng_awdl_handle_sleep(struct sheng_awdl_ioctl_state *st,
                                           const struct sheng_awdl_ops *ops) {
  if (!st || !ops) return;
  st->sleeping = 1u;
  st->power_on = 0u;
  st->sync_enabled = 0u;
  st->sync_requested = 0u;
  st->oper_mode = SHENG_AWDL_OPER_MODE_AUTO;
  st->peer_traffic_active = 0u;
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

static inline int sheng_awdl_want_active(const struct sheng_awdl_ioctl_state *st) {
  return (st->power_on &&
          !st->sleeping &&
          st->oper_mode != SHENG_AWDL_OPER_MODE_SUSPENDED &&
          (st->sync_requested || st->peer_traffic_active > 0u)) ? 1 : 0;
}

static inline void sheng_awdl_sync_hardware(struct sheng_awdl_ioctl_state *st,
                                            const struct sheng_awdl_ops *ops) {
  int want = sheng_awdl_want_active(st);
  if ((uint8_t)want == st->sync_enabled) {
    if (want && ops->wake_worker) ops->wake_worker(ops->ctx);
    return;
  }
  st->sync_enabled = (uint8_t)want;
  /* Ath12kWifi nw_awdl_proto_set_enabled treats driver oper_mode 0 as OFF and
   * non-zero (NW_AWDL_OPER_MODE_AUTO = 1) as ON; keep Apple80211's wire enum
   * (0=AUTO, 1=MANUAL, 2=SUSPENDED) separate from the driver enable flag. */
  uint32_t drv_mode = want ? 1u : 0u;
  if (ops->configure) ops->configure(ops->ctx, want, drv_mode, st->mac);
  if (ops->wake_worker) ops->wake_worker(ops->ctx);
  if (ops->set_link) ops->set_link(ops->ctx, want);
  if (ops->post_event) {
    uint32_t ev = want ? 2u : 0u;
    ops->post_event(ops->ctx, SHENG_A80211_EV_AWDL_SYNC_STATE, &ev, sizeof(ev));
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

  /* Cleanly decline NAN queries (not advertised on WCN7850) so wifip2pd
   * stays on pure software AWDL without retry storms. */
  if (sheng_awdl_is_nan_ioctl(req_type)) {
    st->nan_rejects++;
    return err->err_opnotsupp;
  }
  if (req_type == SHENG_A80211_LLW_IF_CREATE) {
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
    case SHENG_A80211_COUNTRY_CODE: {
      if (!buf || len < 2u) return err->err_inval;
      char c0 = (char)buf[0], c1 = (char)buf[1];
      if (c0 >= 'a' && c0 <= 'z') c0 = (char)(c0 - ('a' - 'A'));
      if (c1 >= 'a' && c1 <= 'z') c1 = (char)(c1 - ('a' - 'A'));
      char cc[3] = { c0, c1, '\0' };
      if (!sheng_awdl_cc_is_alpha2(cc)) return err->err_inval;
      st->country_code[0] = cc[0];
      st->country_code[1] = cc[1];
      st->country_code[2] = '\0';
      st->country_explicit = 1u;
      uint16_t freqs[16];
      uint32_t m = st->master_chan, s = st->sec_master_chan;
      uint8_t seq[16];
      sheng_awdl_country_defaults(cc, &m, &s, seq, freqs);
      if (!st->custom_master_chan) {
        st->master_chan = m;
        st->sec_master_chan = s;
      }
      if (!st->custom_chanseq) {
        memcpy(st->chanseq, seq, sizeof(seq));
        if (ops->set_chanseq) (void)ops->set_chanseq(ops->ctx, freqs, 16u);
        if (ops->wake_worker) ops->wake_worker(ops->ctx);
      }
      if (ops->post_event) ops->post_event(ops->ctx, SHENG_A80211_EV_COUNTRY_CODE, cc, 3u);
      return 0;
    }
    case SHENG_A80211_VIRTUAL_IF_CREATE: {
      uint32_t role = (uint32_t)(*req_val);
      if (buf && len >= 16u) memcpy(&role, buf + 12, 4);
      return (role == SHENG_AWDL_VIRT_ROLE_AWDL) ? 0 : err->err_opnotsupp;
    }
    case SHENG_A80211_VIRTUAL_IF_DELETE:
      return 0;
    case SHENG_A80211_AWDL_OPER_MODE: {
      uint32_t mode = (uint32_t)(*req_val);
      if (buf && len >= 8u) {
        memcpy(&mode, buf + 4, 4);
      } else if (buf && len >= 4u) {
        memcpy(&mode, buf, 4);
      }
      if (mode > SHENG_AWDL_OPER_MODE_SUSPENDED) return err->err_inval;
      st->oper_mode = mode;
      sheng_awdl_sync_hardware(st, ops);
      return 0;
    }
    case SHENG_A80211_AWDL_SYNC_ENABLED: {
      /* macOS 27 apple80211_awdl_sync_enabled is 12 bytes with enabled at +8
       * (verified against IO80211AWDLPeerManager::setAwdlSyncEnabled and wifip2pd). */
      uint32_t en = (*req_val != 0) ? 1u : 0u;
      if (buf && len >= 12u) memcpy(&en, buf + 8, 4);
      else if (buf && len >= 8u) memcpy(&en, buf + 4, 4);
      else if (buf && len >= 4u) memcpy(&en, buf, 4);
      if (en != 0u) {
        st->sync_requested = 1u;
      } else {
        st->sync_requested = 0u;
        st->peer_traffic_active = 0u;
      }
      sheng_awdl_sync_hardware(st, ops);
      return 0;
    }
    case SHENG_A80211_AWDL_SYNC_CHANSEQ: {
      /* Accept:
       * 1) macOS 27 400-byte apple80211_awdl_sync_channel_sequence:
       *    {u32 ver=1, u8 step, u8 count, u8 enc, u8 dup, u32 fill, sheng_wifi_channel[32]}
       * 2) Compact {u32 ver=1, u32 count, u8 ch[16]} (24 B)
       * 3) Raw 16 channel bytes */
      if (!buf || len < 4u) return err->err_inval;
      uint16_t freqs[16];
      uint8_t chans[16];
      memset(freqs, 0, sizeof(freqs));
      memset(chans, 0, sizeof(chans));
      size_t count = 0;
      uint32_t ver = 0;
      memcpy(&ver, buf, 4);
      if (len >= 24u && ver == 1u && buf[5] >= 1u && buf[5] <= 32u &&
          (12u + (uint32_t)buf[5] * 12u) <= len) {
        size_t c = buf[5];
        if (c > 16u) c = 16u;
        for (size_t i = 0; i < c; i++) {
          uint32_t ch = 0, flags = 0;
          memcpy(&ch, buf + 12u + i * 12u + 4u, 4);
          memcpy(&flags, buf + 12u + i * 12u + 8u, 4);
          uint16_t f = 0u;
          if (flags != 0u) f = (uint16_t)sheng_wifi_channel_mhz(ch, flags);
          if (!f && ch <= 255u) f = sheng_awdl_chan_to_freq_mhz((uint8_t)ch);
          freqs[i] = f;
          chans[i] = f ? (uint8_t)sheng_wifi_channel_number(f) : 0u;
        }
        count = c;
      } else if (len >= 16u && len < 24u) {
        for (size_t i = 0; i < 16u; i++) {
          freqs[i] = sheng_awdl_chan_to_freq_mhz(buf[i]);
          chans[i] = freqs[i] ? buf[i] : 0u;
        }
        count = 16u;
      } else if (len >= 24u) {
        uint32_t c = 0;
        memcpy(&c, buf + 4, 4);
        if (c == 0u || c > 16u) c = 16u;
        for (size_t i = 0; i < c && (8u + i) < len; i++) {
          freqs[i] = sheng_awdl_chan_to_freq_mhz(buf[8u + i]);
          chans[i] = freqs[i] ? buf[8u + i] : 0u;
        }
        count = c;
      } else {
        for (size_t i = 0; i < len; i++) {
          freqs[i] = sheng_awdl_chan_to_freq_mhz(buf[i]);
          chans[i] = freqs[i] ? buf[i] : 0u;
        }
        count = len;
      }
      int has_any = 0;
      for (size_t i = 0; i < count; i++) {
        if (freqs[i] != 0u) { has_any = 1; break; }
      }
      if (count > 0u && has_any) {
        memcpy(st->chanseq, chans, sizeof(st->chanseq));
        st->custom_chanseq = 1u;
        if (ops->set_chanseq) {
          int rc = ops->set_chanseq(ops->ctx, freqs, count);
          if (rc < 0) return err->err_inval;
          if (ops->wake_worker) ops->wake_worker(ops->ctx);
        }
        if (ops->post_event) ops->post_event(ops->ctx, SHENG_A80211_EV_AWDL_CHAN_SEQ, NULL, 0u);
      }
      return 0;
    }
    case SHENG_A80211_AWDL_PEER_TRAFFIC: {
      uint32_t active = 1u;
      if (buf && len > 0u) {
        size_t take = len < sizeof(st->peer_traffic_blob) ? len : sizeof(st->peer_traffic_blob);
        memcpy(st->peer_traffic_blob, buf, take);
        st->peer_traffic_len = (uint16_t)take;
        if (len >= SHENG_AWDL_PEER_TRAFFIC_ACTIVE_OFF + 4u) {
          memcpy(&active, buf + SHENG_AWDL_PEER_TRAFFIC_ACTIVE_OFF, 4);
        }
      }
      if (active != 0u) {
        st->peer_traffic_active++;
      } else if (st->peer_traffic_active > 0u) {
        st->peer_traffic_active--;
      }
      sheng_awdl_sync_hardware(st, ops);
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
    case SHENG_A80211_AWDL_GUARD_TIME:
      st->guard_time = (uint32_t)(*req_val);
      if (buf && len >= 8u) memcpy(&st->guard_time, buf + 4, 4);
      return 0;
    case SHENG_A80211_AWDL_PRESENCE_MODE:
      st->presence_mode = (uint32_t)(*req_val);
      if (buf && len >= 8u) memcpy(&st->presence_mode, buf + 4, 4);
      return 0;
    case SHENG_A80211_AWDL_STRATEGY:
      st->strategy = (uint32_t)(*req_val);
      if (buf && len >= 8u) memcpy(&st->strategy, buf + 4, 4);
      return 0;
    case SHENG_A80211_AWDL_MASTER_CHAN:
      st->master_chan = (uint32_t)(*req_val);
      if (buf && len >= 8u) memcpy(&st->master_chan, buf + 4, 4);
      st->custom_master_chan = 1u;
      return 0;
    case SHENG_A80211_AWDL_SEC_MASTER_CHAN:
      st->sec_master_chan = (uint32_t)(*req_val);
      if (buf && len >= 8u) memcpy(&st->sec_master_chan, buf + 4, 4);
      st->custom_master_chan = 1u;
      return 0;
    case SHENG_A80211_AWDL_PREF_CHANNELS:
      if (buf && len >= 12u) {
        memcpy(&st->master_chan, buf + 4, 4);
        memcpy(&st->sec_master_chan, buf + 8, 4);
        st->custom_master_chan = 1u;
      }
      return 0;
    case SHENG_A80211_AWDL_SOCIAL_SLOTS:
      st->social_slots = (uint32_t)(*req_val) & 0xffu;
      if (buf && len >= 5u) st->social_slots = buf[4];
      return 0;
    case SHENG_A80211_AWDL_BTLE_STATE:
      st->btle_state = (uint8_t)((*req_val != 0) ? 1u : 0u);
      if (buf && len >= 8u) { uint32_t v = 0; memcpy(&v, buf + 4, 4); st->btle_state = (uint8_t)(v != 0); }
      return 0;
    case SHENG_A80211_AWDL_AF_TX_MODE:
      st->af_tx_mode = (uint32_t)(*req_val);
      if (buf && len >= 8u) memcpy(&st->af_tx_mode, buf + 4, 4);
      return 0;
    case SHENG_A80211_AWDL_ENCRYPTION_TYPE:
      st->encryption_type = (uint32_t)(*req_val);
      if (buf && len >= 8u) memcpy(&st->encryption_type, buf + 4, 4);
      return 0;
    case SHENG_A80211_AWDL_SYNC_TEMPLATE:
      if (buf && len > 0u) {
        size_t take = len < sizeof(st->sync_template) ? len : sizeof(st->sync_template);
        memcpy(st->sync_template, buf, take);
        st->sync_template_len = (uint16_t)take;
      }
      return 0;
    case SHENG_A80211_AWDL_OOB_REQ:
    case SHENG_A80211_AWDL_TX_ACTION:
    case SHENG_A80211_AWDL_SERVICES:
    case SHENG_A80211_AWDL_SERVICE_PARAMS:
      if (ops->wake_worker) ops->wake_worker(ops->ctx);
      return 0;
    case SHENG_A80211_AWDL_ELECTION_PARAMS:
    case SHENG_A80211_AWDL_SYNC_PARAMS:
    case SHENG_A80211_AWDL_EXT_SM_PARAMS:
    case SHENG_A80211_AWDL_CONT_ELECTION:
    case SHENG_A80211_AWDL_AW_AP_ALIGN:
    case SHENG_A80211_AWDL_ELECTION_RSSI_THRESH:
    case SHENG_A80211_AWDL_REALTIME:
    case SHENG_A80211_AWDL_PEER_PRESENCE:
    case SHENG_A80211_AWDL_PEER_SVC_NOTIFY:
    case SHENG_A80211_AWDL_PEER_PARAMS:
    case SHENG_A80211_AWDL_GATEWAY_MAC:
    case SHENG_A80211_AWDL_DYNAMIC_SDB:
    case SHENG_A80211_CHANNEL:
      return 0;
    default:
      st->unknown_ioctls++;
      return err->err_opnotsupp;
    }
  }

  /* ---- GET requests ---- */
  switch (req_type) {
  case SHENG_A80211_SSID:
    *req_len = 0u;
    return 0;
  case SHENG_A80211_POWER: {
    uint32_t w[6] = { 1u, 1u, (uint32_t)(st->power_on && !st->sleeping ? 1u : 0u), 0u, 0u, 0u };
    if (!buf || len == 0u) { *req_val = (int32_t)w[2]; return 0; }
    uint32_t n = len < sizeof(w) ? len : (uint32_t)sizeof(w);
    memcpy(buf, w, n);
    *req_len = n;
    return 0;
  }
  case SHENG_A80211_STATE: {
    uint32_t v = (st->power_on && !st->sleeping &&
                  st->oper_mode != SHENG_AWDL_OPER_MODE_SUSPENDED &&
                  (st->sync_enabled || hw.enabled)) ? 4u : 0u;
    if (!buf || len == 0u) { *req_val = (int32_t)v; return 0; }
    uint32_t w[2] = { 1u, v };
    uint32_t n = len < sizeof(w) ? len : (uint32_t)sizeof(w);
    memcpy(buf, w, n);
    *req_len = n;
    return 0;
  }
  case SHENG_A80211_OP_MODE: {
    /* 0x80 = APPLE80211_M_AWDL */
    uint32_t v = 0x80u;
    if (!buf || len == 0u) { *req_val = (int32_t)v; return 0; }
    uint32_t w[2] = { 1u, v };
    uint32_t n = len < sizeof(w) ? len : (uint32_t)sizeof(w);
    memcpy(buf, w, n);
    *req_len = n;
    return 0;
  }
  case SHENG_A80211_PHY_MODE: {
    uint32_t w[3] = { 1u, SHENG_APPLE80211_SUPPORTED_MODES, SHENG_APPLE80211_MODE_11AC };
    if (!buf || len == 0u) { *req_val = (int32_t)w[2]; return 0; }
    uint32_t n = len < sizeof(w) ? len : (uint32_t)sizeof(w);
    memcpy(buf, w, n);
    *req_len = n;
    return 0;
  }
  case SHENG_A80211_RSSI: {
    uint32_t w[13];
    w[0] = 1u;
    w[1] = 1u;
    w[2] = 0u;
    uint32_t rssi = (uint32_t)(int32_t)(hw.peer_count > 0u ? hw.peers[0].rssi_dbm : -50);
    for (size_t i = 3u; i < 13u; i++) w[i] = rssi;
    if (!buf || len == 0u) { *req_val = (int32_t)rssi; return 0; }
    uint32_t n = len < sizeof(w) ? len : (uint32_t)sizeof(w);
    memcpy(buf, w, n);
    *req_len = n;
    return 0;
  }
  case SHENG_A80211_CARD_CAPS: {
    /* Verified macOS 27 layout: 23-byte raw capability bitmap (no version header).
     * Bit 32 = APPLE80211_CAP_AWDL (set); bit 72 = APPLE80211_CAP_NAN (clear). */
    if (!buf || len == 0u) return err->err_inval;
    uint8_t caps[SHENG_AWDL_CAPS_BYTES];
    memset(caps, 0, sizeof(caps));
    sheng_wifi_caps_fill(caps);
    caps[SHENG_AWDL_CAP_AWDL_BIT / 8u] |= (uint8_t)(1u << (SHENG_AWDL_CAP_AWDL_BIT % 8u));
    caps[SHENG_AWDL_CAP_NAN_BIT / 8u] &= (uint8_t)~(1u << (SHENG_AWDL_CAP_NAN_BIT % 8u));
    uint32_t n = len < SHENG_AWDL_CAPS_BYTES ? len : SHENG_AWDL_CAPS_BYTES;
    memcpy(buf, caps, n);
    *req_len = SHENG_AWDL_CAPS_BYTES;
    return 0;
  }
  case SHENG_A80211_VIRTUAL_IF_ROLE: {
    /* CoreWiFi -[CWFApple80211 virtualInterfaceRole:] passes 4-byte output buffer
     * (room == 4 -> user client returns req_val; ioctl path fills 4-byte buf). */
    *req_val = (int32_t)SHENG_AWDL_VIRT_ROLE_AWDL;
    if (buf && len >= 4u) {
      uint32_t role = SHENG_AWDL_VIRT_ROLE_AWDL;
      memcpy(buf, &role, 4u);
      *req_len = 4u;
    }
    return 0;
  }
  case SHENG_A80211_VIRTUAL_IF_PARENT: {
    if (!buf || len < 4u) return err->err_inval;
    uint32_t n = len < 16u ? len : 16u;
    memset(buf, 0, n);
    memcpy(buf, "en0", 4u);
    *req_len = n;
    return 0;
  }
  case SHENG_A80211_CHANNEL: {
    if (!buf || len < 16u) return err->err_inval;
    sheng_awdl_refresh_country(st, ops, NULL);
    uint32_t freq = hw.current_freq_mhz ? hw.current_freq_mhz : sheng_awdl_chan_to_freq_mhz((uint8_t)st->master_chan);
    if (!freq) freq = 5745u;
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
  case SHENG_A80211_CHANNELS_INFO: {
    if (!buf || len < 16u) return err->err_inval;
    uint32_t hdr[4] = { 1u, 0u, 0u, 0u };
    memcpy(buf, hdr, sizeof(hdr));
    *req_len = sizeof(hdr);
    return 0;
  }
  case SHENG_A80211_DRIVER_VERSION:
  case SHENG_A80211_HARDWARE_VERSION: {
    if (!buf || len == 0u) return err->err_inval;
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
    char cc[3];
    sheng_awdl_refresh_country(st, ops, cc);
    uint32_t n = len < 3u ? len : 3u;
    memcpy(buf, cc, n);
    *req_len = 3u;
    return 0;
  }
  case SHENG_A80211_BSSID: {
    if (!buf || len < 6u) return err->err_inval;
    memcpy(buf, kShengAwdlBssid, 6u);
    *req_len = 6u;
    return 0;
  }
  case SHENG_A80211_AWDL_OPER_MODE: {
    uint32_t v = st->oper_mode;
    if (!buf || len == 0u) { *req_val = (int32_t)v; return 0; }
    uint32_t w[2] = { 1u, v };
    uint32_t n = len < sizeof(w) ? len : (uint32_t)sizeof(w);
    memcpy(buf, w, n);
    *req_len = n;
    return 0;
  }
  case SHENG_A80211_AWDL_SYNC_ENABLED: {
    uint32_t v = (st->oper_mode != SHENG_AWDL_OPER_MODE_SUSPENDED &&
                  (st->sync_enabled || hw.enabled)) ? 1u : 0u;
    if (!buf || len == 0u) { *req_val = (int32_t)v; return 0; }
    /* macOS 27 apple80211_awdl_sync_enabled is 12 bytes with enabled at +8. */
    uint32_t w[3] = { 1u, 0u, v };
    uint32_t n = len < sizeof(w) ? len : (uint32_t)sizeof(w);
    memcpy(buf, w, n);
    *req_len = n;
    return 0;
  }
  case SHENG_A80211_AWDL_SYNC_STATE: {
    uint32_t v = 0u;
    if (st->oper_mode != SHENG_AWDL_OPER_MODE_SUSPENDED) {
      if (st->sync_enabled) v = (hw.enabled && !hw.is_master) ? 1u : 2u;
      else if (hw.enabled) v = hw.is_master ? 2u : 1u;
    }
    if (!buf || len == 0u) { *req_val = (int32_t)v; return 0; }
    uint32_t w[6] = { 1u, v, 0u, 0u, 0u, 0u };
    uint32_t n = len < sizeof(w) ? len : (uint32_t)sizeof(w);
    memcpy(buf, w, n);
    *req_len = n;
    return 0;
  }
  case SHENG_A80211_AWDL_ELECTION_ID:
  case SHENG_A80211_AWDL_ELECTION_METRIC:
  case SHENG_A80211_AWDL_GUARD_TIME:
  case SHENG_A80211_AWDL_PRESENCE_MODE:
  case SHENG_A80211_AWDL_CONT_ELECTION:
  case SHENG_A80211_AWDL_STRATEGY:
  case SHENG_A80211_AWDL_MASTER_CHAN:
  case SHENG_A80211_AWDL_SEC_MASTER_CHAN:
  case SHENG_A80211_AWDL_SOCIAL_SLOTS:
  case SHENG_A80211_AWDL_BTLE_STATE:
  case SHENG_A80211_AWDL_AF_TX_MODE:
  case SHENG_A80211_AWDL_ENCRYPTION_TYPE: {
    sheng_awdl_refresh_country(st, ops, NULL);
    uint32_t v = 0u;
    uint32_t max_bytes = 8u;
    if (req_type == SHENG_A80211_AWDL_ELECTION_ID) v = st->election_id;
    else if (req_type == SHENG_A80211_AWDL_ELECTION_METRIC) {
      v = hw.self_metric ? hw.self_metric : st->election_metric;
      max_bytes = 12u;
    } else if (req_type == SHENG_A80211_AWDL_GUARD_TIME) v = st->guard_time;
    else if (req_type == SHENG_A80211_AWDL_PRESENCE_MODE) v = st->presence_mode ? st->presence_mode : 4u;
    else if (req_type == SHENG_A80211_AWDL_CONT_ELECTION) v = 1u;
    else if (req_type == SHENG_A80211_AWDL_STRATEGY) { v = st->strategy; max_bytes = 24u; }
    else if (req_type == SHENG_A80211_AWDL_MASTER_CHAN) v = st->master_chan;
    else if (req_type == SHENG_A80211_AWDL_SEC_MASTER_CHAN) v = st->sec_master_chan;
    else if (req_type == SHENG_A80211_AWDL_SOCIAL_SLOTS) v = st->social_slots & 0xffu;
    else if (req_type == SHENG_A80211_AWDL_BTLE_STATE) { v = st->btle_state; max_bytes = 28u; }
    else if (req_type == SHENG_A80211_AWDL_AF_TX_MODE) v = st->af_tx_mode;
    else if (req_type == SHENG_A80211_AWDL_ENCRYPTION_TYPE) v = st->encryption_type;
    if (!buf || len == 0u) { *req_val = (int32_t)v; return 0; }
    uint32_t n = len < max_bytes ? len : max_bytes;
    memset(buf, 0, n);
    uint32_t w[2] = { 1u, v };
    memcpy(buf, w, n < sizeof(w) ? n : sizeof(w));
    *req_len = n;
    return 0;
  }
  case SHENG_A80211_AWDL_SYNC_CHANSEQ: {
    if (!buf || len < 24u) return err->err_inval;
    sheng_awdl_refresh_country(st, ops, NULL);
    uint8_t seq[16];
    int hw_has = 0;
    for (size_t i = 0; i < 16u; i++) {
      if (hw.chanseq[i] != 0u) { hw_has = 1; break; }
    }
    memcpy(seq, hw_has ? hw.chanseq : st->chanseq, 16u);
    if (len >= SHENG_AWDL_CHANSEQ_WIRE_BYTES) {
      memset(buf, 0, SHENG_AWDL_CHANSEQ_WIRE_BYTES);
      uint32_t ver = 1u;
      memcpy(buf, &ver, 4);
      buf[4] = 3u;  /* step_count = 3 (16 TU steps) */
      buf[5] = 16u; /* count = 16 slots */
      buf[6] = 1u;  /* encoding = 1 (simple channel) */
      buf[7] = 0u;  /* duplicate_count = 0 */
      for (uint32_t i = 0; i < 16u; i++) {
        uint16_t freq = sheng_awdl_chan_to_freq_mhz(seq[i]);
        if (!freq) continue;
        struct sheng_wifi_channel ch;
        ch.version = 1u;
        ch.channel = seq[i];
        ch.flags = sheng_wifi_channel_flags(freq, NW_BW_20);
        memcpy(buf + 12u + i * sizeof(ch), &ch, sizeof(ch));
      }
      *req_len = SHENG_AWDL_CHANSEQ_WIRE_BYTES;
      return 0;
    }
    uint32_t hdr[2] = { 1u, 16u };
    memcpy(buf, hdr, 8);
    memcpy(buf + 8, seq, 16);
    *req_len = 24u;
    return 0;
  }
  case SHENG_A80211_AWDL_ELECTION_PARAMS: {
    if (!buf || len < 32u) return err->err_inval;
    uint32_t n = len < SHENG_AWDL_ELECTION_PARAMS_BYTES ? len : SHENG_AWDL_ELECTION_PARAMS_BYTES;
    memset(buf, 0, n);
    uint32_t w[6] = {
      1u, (uint32_t)hw.dist_to_master, hw.master_counter,
      hw.self_metric ? hw.self_metric : st->election_metric,
      hw.master_metric ? hw.master_metric : st->election_metric,
      (uint32_t)hw.is_master,
    };
    memcpy(buf, w, sizeof(w));
    memcpy(buf + 24, hw.enabled ? hw.master_mac : st->mac, 6);
    *req_len = n;
    return 0;
  }
  case SHENG_A80211_AWDL_SYNC_PARAMS: {
    if (!buf || len < 20u) return err->err_inval;
    sheng_awdl_refresh_country(st, ops, NULL);
    uint32_t w[6] = {
      1u, 16u /* AW period TU */, st->presence_mode ? st->presence_mode : 4u,
      st->master_chan, st->sec_master_chan, 0u,
    };
    uint32_t n = len < sizeof(w) ? len : (uint32_t)sizeof(w);
    memcpy(buf, w, n);
    *req_len = n;
    return 0;
  }
  case SHENG_A80211_AWDL_STATISTICS: {
    if (!buf || len < 32u) return err->err_inval;
    uint32_t n = len < SHENG_AWDL_STATISTICS_MAX_BYTES ? len : SHENG_AWDL_STATISTICS_MAX_BYTES;
    memset(buf, 0, n);
    uint32_t w[8] = { 1u, hw.tx_psf, hw.tx_mif, hw.rx_psf, hw.rx_mif, hw.tx_data, hw.rx_data, hw.rx_dropped };
    memcpy(buf, w, sizeof(w));
    *req_len = n;
    return 0;
  }
  case SHENG_A80211_AWDL_PEER_DB: {
    if (!buf || len < 8u) return err->err_inval;
    uint32_t cap = len < SHENG_AWDL_PEER_DB_MAX_BYTES ? len : SHENG_AWDL_PEER_DB_MAX_BYTES;
    uint32_t hdr[2] = { 1u, hw.peer_count };
    memcpy(buf, hdr, 8);
    uint32_t avail = (cap - 8u) / 16u;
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
    if (!buf || len < 12u) return err->err_inval;
    sheng_awdl_refresh_country(st, ops, NULL);
    uint32_t w[3] = { 1u, st->master_chan, st->sec_master_chan };
    memcpy(buf, w, sizeof(w));
    *req_len = sizeof(w);
    return 0;
  }
  case SHENG_A80211_AWDL_PEER_TRAFFIC: {
    if (!buf || len < 4u) return err->err_inval;
    uint32_t n = len < SHENG_AWDL_PEER_TRAFFIC_BYTES ? len : SHENG_AWDL_PEER_TRAFFIC_BYTES;
    memset(buf, 0, n);
    if (st->peer_traffic_len > 0u) {
      uint32_t copy = st->peer_traffic_len < n ? st->peer_traffic_len : n;
      memcpy(buf, st->peer_traffic_blob, copy);
    } else {
      uint32_t ver = 1u;
      memcpy(buf, &ver, 4);
    }
    *req_len = n;
    return 0;
  }
  case SHENG_A80211_AWDL_SYNC_TEMPLATE: {
    if (!buf || len == 0u) return err->err_inval;
    uint32_t n = st->sync_template_len < len ? st->sync_template_len : len;
    if (n > 0u) memcpy(buf, st->sync_template, n);
    *req_len = st->sync_template_len;
    return 0;
  }
  case SHENG_A80211_AWDL_SERVICES:
  case SHENG_A80211_AWDL_SERVICE_PARAMS:
  case SHENG_A80211_AWDL_EXT_SM_PARAMS:
  case SHENG_A80211_AWDL_AW_AP_ALIGN:
  case SHENG_A80211_AWDL_ELECTION_RSSI_THRESH:
  case SHENG_A80211_PEER_DATA_STATS:
  case SHENG_A80211_AWDL_REALTIME:
  case SHENG_A80211_AWDL_PEER_PRESENCE:
  case SHENG_A80211_AWDL_GATEWAY_MAC:
  case SHENG_A80211_AWDL_CHAN_MAP:
  case SHENG_A80211_AWDL_DYNAMIC_SDB: {
    if (!buf || len == 0u) { *req_val = 0; return 0; }
    memset(buf, 0, len);
    if (len >= 4u) {
      uint32_t ver = 1u;
      memcpy(buf, &ver, 4);
    }
    *req_len = len;
    return 0;
  }
  case SHENG_A80211_AWDL_VHT_CAP: {
    if (!buf || len < 8u) return err->err_inval;
    uint32_t n = len < 40u ? len : 40u;
    memset(buf, 0, n);
    uint32_t w[2] = { 1u, 0x038001b2u };
    memcpy(buf, w, sizeof(w));
    *req_len = n;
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
