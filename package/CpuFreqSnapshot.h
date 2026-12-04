// SPDX-License-Identifier: BSD-2-Clause-Patent
#ifndef SHENG_CPU_FREQ_SNAPSHOT_H
#define SHENG_CPU_FREQ_SNAPSHOT_H
#include <stddef.h>
#include <stdint.h>
#ifndef __cplusplus
#include <stdbool.h>
#endif

enum { SHENG_CPUFREQ_SNAPSHOT_TEXT = 2048 };
enum {
    SHENG_CPUFREQ_LUT_VERSION = 2,
    SHENG_CPUFREQ_LUT_DOMAINS = 3,
    SHENG_CPUFREQ_LUT_ENTRIES = 40,
    SHENG_CPUFREQ_LUT_FLAG_CAPTURED = 1u << 0,
    SHENG_CPUFREQ_LUT_FLAG_ENABLED = 1u << 1,
    SHENG_CPUFREQ_LUT_FLAG_DUPLICATE_FREQUENCY = 1u << 2
};
#define SHENG_CPUFREQ_LUT_NO_DUPLICATE_INDEX UINT32_C(0xffffffff)

enum {
    SHENG_CPUFREQ_PM_AUTO = 0u,
    SHENG_CPUFREQ_PM_LOW_POWER = 1u,
    SHENG_CPUFREQ_PM_HIGH_POWER = 2u,
    SHENG_CPUFREQ_HID_NONE = 0u,
    SHENG_CPUFREQ_HID_GENTLE = 1u,
    SHENG_CPUFREQ_HID_FULL = 2u,
    SHENG_CPUFREQ_L3_MIN = 0u,
    SHENG_CPUFREQ_L3_ADAPTIVE = 1u,
    SHENG_CPUFREQ_L3_MAX = 2u,
    SHENG_CPUFREQ_LPM_D1_MAX_KHZ = 1600000u,
    SHENG_CPUFREQ_LPM_D2_MAX_KHZ = 1800000u,
    SHENG_CPUFREQ_LPM_HID_MAX_MS = 200u,
    SHENG_CPUFREQ_LPM_HID_PCT = 60u
};

/* Effective governor policy computed purely from (power_mode, panel_off, thermal_level) and boot defaults. */
typedef struct {
    uint32_t max_khz[3];         /* 0 = uncapped non-turbo max; otherwise domain d ceiling in kHz */
    uint8_t  thermal_pct;        /* percentage of non-turbo max allowed under thermal pressure (40..100) */
    uint8_t  allow_turbo;        /* 0 = disable turbo (l.count), 1 = allow turbo when boostAdmitted */
    uint8_t  hid_boost_mode;     /* 0 = none, 1 = gentle (60% of effMax, <=200ms), 2 = full effMax */
    uint8_t  allow_framing;      /* 0 = suppress frame floors, 1 = apply frame_pct[d] */
    uint8_t  allow_quiet_floor;  /* 0 = suppress P-domain 50% quiet floor, 1 = keep */
    uint8_t  frame_pct[3];       /* effective frame floor percentage for d0, d1, d2 */
    uint8_t  l3_mode;            /* SHENG_CPUFREQ_L3_MIN / ADAPTIVE / MAX */
    uint8_t  mem_bcm_max_tier;   /* 0 = Tier 0, 1 = Tier 1 (no ACV), 2 = Tier 2 + ACV */
    uint8_t  sched_low_power;    /* 1 = bias AMP P-cluster scheduler toward A710 before waking X3 */
    uint16_t poll_active_ms;     /* governor active window in ms */
    uint16_t poll_idle_ms;       /* governor idle window in ms */
} sheng_cpufreq_policy;

static inline uint8_t sheng_cpufreq_u8_min(uint8_t a, uint8_t b)
{
    return a < b ? a : b;
}

static inline sheng_cpufreq_policy sheng_cpufreq_compute_policy(
    uint32_t power_mode,
    uint32_t panel_off,
    uint32_t thermal_level,
    uint32_t base_frame_e,
    uint32_t base_frame_p,
    uint32_t base_frame_prime)
{
    sheng_cpufreq_policy p;
    p.max_khz[0] = 0u;
    p.max_khz[1] = 0u;
    p.max_khz[2] = 0u;
    p.thermal_pct = 100u;
    p.allow_turbo = 1u;
    p.hid_boost_mode = SHENG_CPUFREQ_HID_FULL;
    p.allow_framing = 1u;
    p.allow_quiet_floor = 1u;
    p.frame_pct[0] = (uint8_t)(base_frame_e > 100u ? 100u : base_frame_e);
    p.frame_pct[1] = (uint8_t)(base_frame_p > 100u ? 100u : base_frame_p);
    p.frame_pct[2] = (uint8_t)(base_frame_prime > 100u ? 100u : base_frame_prime);
    p.l3_mode = SHENG_CPUFREQ_L3_MAX;
    p.mem_bcm_max_tier = 2u;
    p.sched_low_power = 0u;
    p.poll_active_ms = 8u;
    p.poll_idle_ms = 16u;

    if (power_mode == SHENG_CPUFREQ_PM_LOW_POWER) {
        p.max_khz[1] = SHENG_CPUFREQ_LPM_D1_MAX_KHZ;
        p.max_khz[2] = SHENG_CPUFREQ_LPM_D2_MAX_KHZ;
        p.allow_turbo = 0u;
        p.hid_boost_mode = SHENG_CPUFREQ_HID_GENTLE;
        p.frame_pct[0] = sheng_cpufreq_u8_min(p.frame_pct[0], 50u);
        p.frame_pct[1] = sheng_cpufreq_u8_min(p.frame_pct[1], 55u);
        p.frame_pct[2] = sheng_cpufreq_u8_min(p.frame_pct[2], 60u);
        p.l3_mode = SHENG_CPUFREQ_L3_ADAPTIVE;
        p.mem_bcm_max_tier = 1u;
        p.sched_low_power = 1u;
    }

    if (panel_off) {
        p.allow_turbo = 0u;
        p.hid_boost_mode = SHENG_CPUFREQ_HID_NONE;
        p.allow_framing = 0u;
        p.allow_quiet_floor = 0u;
        p.l3_mode = sheng_cpufreq_u8_min(p.l3_mode, SHENG_CPUFREQ_L3_ADAPTIVE);
        p.mem_bcm_max_tier = sheng_cpufreq_u8_min(p.mem_bcm_max_tier, 1u);
        p.poll_active_ms = 32u;
        p.poll_idle_ms = 50u;
    }

    if (thermal_level >= 1u) {
        p.allow_turbo = 0u;
        p.l3_mode = sheng_cpufreq_u8_min(p.l3_mode, SHENG_CPUFREQ_L3_ADAPTIVE);
        p.mem_bcm_max_tier = sheng_cpufreq_u8_min(p.mem_bcm_max_tier, 1u);
        if (thermal_level == 1u) {
            p.thermal_pct = 85u;
        } else if (thermal_level == 2u) {
            p.thermal_pct = 70u;
            p.hid_boost_mode = sheng_cpufreq_u8_min(p.hid_boost_mode, SHENG_CPUFREQ_HID_GENTLE);
        } else if (thermal_level == 3u) {
            p.thermal_pct = 55u;
            p.hid_boost_mode = SHENG_CPUFREQ_HID_NONE;
            p.allow_framing = 0u;
            p.allow_quiet_floor = 0u;
            p.l3_mode = SHENG_CPUFREQ_L3_MIN;
            p.mem_bcm_max_tier = 0u;
        } else {
            p.thermal_pct = 40u;
            p.hid_boost_mode = SHENG_CPUFREQ_HID_NONE;
            p.allow_framing = 0u;
            p.allow_quiet_floor = 0u;
            p.l3_mode = SHENG_CPUFREQ_L3_MIN;
            p.mem_bcm_max_tier = 0u;
        }
    }

    return p;
}

/* Lowest safe OPP index for domain d during sleep quiesce or ceiling enforcement, respecting d0 E-floor. */
static inline unsigned sheng_cpufreq_min_safe_index(
    const uint32_t *khz,
    unsigned count,
    unsigned domain,
    uint32_t e_floor_khz)
{
    if (!count || !khz) return 0u;
    const unsigned top = count - 1u;
    if (domain == 0u && e_floor_khz > 0u && khz[top] >= 1500000u) {
        unsigned idx = 0u;
        while (idx < top && khz[idx] < e_floor_khz) ++idx;
        return idx;
    }
    return 0u;
}

/* Highest non-turbo LUT index allowed under domain kHz ceiling and thermal percentage, never violating d0 E-floor. */
static inline unsigned sheng_cpufreq_effective_max_index(
    const uint32_t *khz,
    unsigned count,
    unsigned domain,
    uint32_t max_khz,
    uint8_t thermal_pct,
    uint32_t e_floor_khz)
{
    if (!count || !khz) return 0u;
    const unsigned top = count - 1u;
    const unsigned min_idx = sheng_cpufreq_min_safe_index(khz, count, domain, e_floor_khz);
    uint32_t cap = khz[top];
    if (max_khz > 0u && max_khz < cap) cap = max_khz;
    if (thermal_pct > 0u && thermal_pct < 100u) {
        const uint32_t therm_cap = (uint32_t)((uint64_t)khz[top] * (uint64_t)thermal_pct / 100ull);
        if (therm_cap < cap) cap = therm_cap;
    }
    unsigned best = min_idx;
    for (unsigned i = min_idx; i <= top; ++i) {
        if (khz[i] <= cap) best = i;
    }
    return best;
}

/* Target L3 LUT index for the active policy and cluster load. */
static inline unsigned sheng_cpufreq_l3_target_index(
    unsigned l3_count,
    uint8_t l3_mode,
    uint32_t max_busy_pm,
    int framing)
{
    if (!l3_count) return 0u;
    const unsigned top = l3_count - 1u;
    if (l3_mode >= SHENG_CPUFREQ_L3_MAX) return top;
    if (l3_mode == SHENG_CPUFREQ_L3_MIN) return 0u;
    if (max_busy_pm >= 700u) return (top * 2u) / 3u;
    if (max_busy_pm >= 350u || framing) return top / 2u;
    return 0u;
}

// Versioned, fixed-width copy of the EPSS frequency LUT. Rows contain the exact
// 32-bit MMIO value. A captured domain always contains all 40 rows;
// duplicate_frequency_index marks the second row of the first adjacent equal-
// frequency pair as an analysis candidate, not a proven table terminator. No
// pointer or live register mapping crosses this ABI.
typedef struct {
    uint32_t flags;
    uint32_t row_count;
    uint32_t first_cpu;
    uint32_t cpu_count;
    uint64_t register_base;
    uint64_t sample_ns;
    uint32_t duplicate_frequency_index;
    uint32_t row[SHENG_CPUFREQ_LUT_ENTRIES];
} sheng_cpufreq_lut_domain;

typedef struct {
    uint32_t version;
    uint32_t byte_size;
    uint32_t domain_count;
    uint32_t entries_per_domain;
    sheng_cpufreq_lut_domain domain[SHENG_CPUFREQ_LUT_DOMAINS];
} sheng_cpufreq_lut_snapshot;

#ifdef __cplusplus
extern "C" {
#endif
// Copies a cached sample under the governor lock; formats after unlocking. No hardware or storage access.
size_t sheng_cpufreq_snapshot_text(char *out, size_t capacity);
// Copies only the cached LUT under the sampler lock. Returns 0 for a short buffer.
size_t sheng_cpufreq_lut_snapshot_copy(void *out, size_t capacity);
#ifdef __cplusplus
}
#endif
#endif
