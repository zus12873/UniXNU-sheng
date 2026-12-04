#!/usr/bin/env python3
"""Host checks of the production nits/level mapping in AppleARMBacklight.cpp."""
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
PACKAGE = ROOT / 'kits/sheng' if (ROOT / 'kits/sheng').is_dir() else ROOT / 'package'
source = (PACKAGE / 'AppleARMBacklight.cpp').read_text()


def function(name):
    start = source.index('    static uint32_t ' + name + '(')
    opening = source.index('{', start)
    depth = 1
    end = opening + 1
    while depth:
        depth += (source[end] == '{') - (source[end] == '}')
        end += 1
    return source[start:end]


const_start = source.index('#if defined(XNU_TARGET_OS_OSX) && XNU_TARGET_OS_OSX\nconstexpr uint32_t kMinNits')
const_end = source.index('\nconstexpr uint32_t kStepMs', const_start)
constants = source[const_start:const_end]

program = r'''
#include <stdint.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include "LidClamshell.h"
#include "ShengPowerPolicy.h"
CONSTANTS
FUNCTIONS
static unsigned checks;
static void check(bool ok, const char *message) {
    ++checks;
    if (!ok) { fprintf(stderr, "FAIL: %s\n", message); exit(1); }
}
int main() {
#if defined(XNU_TARGET_OS_OSX) && XNU_TARGET_OS_OSX
    check(kMinNits == 15 && kMidNits == 140 && kMaxNits == 500 && kMinLevel == 892 && kMaxLevel == 2047,
          "preserved macOS curve endpoints");
    // Minimum brightness (0% slider / lowest F1 notch) turns panel completely off (0), matching sleep/lid dark.
    check(levelForNits(INT32_MIN) == 0, "negative request blanks panel to 0");
    check(levelForNits(0) == 0, "zero request blanks panel to 0");
    check(levelForNits(15 << 16) == 0, "LminProduct (slider 0%) blanks panel to 0");
    // Strictly above 0% (1 notch or fine step) restores soft visible brightness >= kMinLevel.
    check(levelForNits((15 << 16) + 1) == 892, "just above minimum maps to kMinLevel");
    check(levelForNits(17 << 16) > 892 && levelForNits(17 << 16) < 1000, "1 notch above 0% is softly visible");
    check(levelForNits(500 << 16) == 2047, "maximum endpoint");
    check(levelForNits(INT32_MAX) == 2047, "oversized request clamps");
    check(milliNitsForLevel(0) == 0, "off level reports 0 mNits");
    check(milliNitsForLevel(1) == 15000, "low non-zero readback clamps to kMinNits");
    check(milliNitsForLevel(892) == 15000, "floor readback matches kMinNits");
    check(milliNitsForLevel(2047) == 500000, "max readback matches kMaxNits");
    check(milliNitsForLevel(UINT32_MAX) == 500000, "high readback clamps");
    // Display-off, sleep and lid-close still force hardware level 0.
    check(lid_backlight_level(levelForNits(140 << 16), lid_backlight_dark(false, false, true)) == 0,
          "display-off blanks panel to 0");
    check(lid_backlight_level(levelForNits(140 << 16), lid_backlight_dark(false, true, false)) == 0,
          "system sleep blanks panel to 0");
    check(lid_backlight_level(levelForNits(500 << 16), lid_backlight_dark(true, false, false)) == 0,
          "lid closed blanks panel to 0");
    check(lid_backlight_level(levelForNits(0), lid_backlight_dark(false, false, false)) == 0,
          "awake slider 0% (0 nits) blanks panel to 0");
    check(lid_backlight_level(levelForNits(15 << 16), lid_backlight_dark(false, false, false)) == 0,
          "awake slider 0% (LminProduct) blanks panel to 0");
    check(lid_backlight_level(levelForNits(17 << 16), lid_backlight_dark(false, false, false)) >= 892,
          "awake 1 notch above 0% stays visibly lit");
    // Balanced Low Power Mode scaling (~85% physical nits, never turning non-zero into 0, 0 stays 0).
    check(sheng_backlight_lpm_scale(0, SHENG_PM_LOW_POWER) == 0, "LPM keeps 0 black");
    check(sheng_backlight_lpm_scale(892, SHENG_PM_AUTO) == 892, "Auto preserves level");
    check(sheng_backlight_lpm_scale(2047, SHENG_PM_HIGH_POWER) == 2047, "High Power preserves level");
    check(sheng_backlight_lpm_scale(892, SHENG_PM_LOW_POWER) == 838, "LPM dims kMinLevel without turning off");
    check(sheng_backlight_lpm_scale(1627, SHENG_PM_LOW_POWER) == 1573, "LPM dims mid level ~85% nits");
    check(sheng_backlight_lpm_scale(2047, SHENG_PM_LOW_POWER) == 1993, "LPM dims max level ~85% nits");
    uint32_t prevLpm = 0;
    for (uint32_t lv = 0; lv <= 2047; ++lv) {
        const uint32_t s = sheng_backlight_lpm_scale(lv, SHENG_PM_LOW_POWER);
        check(s <= lv && s >= prevLpm, "LPM scale is bounded and monotonic");
        if (lv > 0) check(s > 0, "LPM never turns non-zero brightness into 0");
        prevLpm = s;
    }
    uint32_t previous = 0;
    for (int32_t fixed = 0; fixed <= (501 << 16); fixed += 256) {
        const uint32_t level = levelForNits(fixed);
        if (fixed <= (15 << 16)) {
            check(level == 0, "at or below minimum endpoint is off (0)");
        } else {
            check(level >= 892 && level <= 2047, "visible output bounded to [892..2047]");
        }
        check(level >= previous, "monotonic request mapping");
        previous = level;
        if (fixed > (15 << 16) && fixed < (500 << 16)) {
            const long double nits = fixed / 65536.0L;
            const long double ideal = logl(nits) / logl(1.003040572L);
            check(fabsl((long double)level - ideal) < 1.5L, "integer curve matches independent exponential inverse");
        }
    }
    previous = 0;
    for (uint32_t level = 892; level <= 2047; ++level) {
        const uint32_t milli = milliNitsForLevel(level);
        check(milli >= previous, "monotonic readback");
        previous = milli;
        if (level > 892) {
            const uint32_t roundtrip = levelForNits((int32_t)(((uint64_t)milli << 16) / 1000));
            check(abs((int)roundtrip - (int)level) <= 1, "roundtrip within one hardware level");
        }
        const long double idealMilli = 1000.0L * powl(1.003040572L, (long double)level);
        const long double clampedIdeal = idealMilli < 15000.0L ? 15000.0L : idealMilli > 500000.0L ? 500000.0L : idealMilli;
        check(fabsl((long double)milli - clampedIdeal) <= 1.0L,
              "readback matches exponential response within one millinit");
    }
    const uint32_t q0 = levelForNits((15 << 16) + 1), q1 = levelForNits((15 << 16) + (485 << 14));
    const uint32_t q2 = levelForNits((15 << 16) + (485 << 15));
    const uint32_t q3 = levelForNits((15 << 16) + 3 * (485 << 14)), q4 = levelForNits(500 << 16);
    check(q1 - q0 > q2 - q1 && q2 - q1 > q3 - q2 && q3 - q2 > q4 - q3,
          "upper quarters increase more gradually than lower quarters");
    check(levelForNits(140 << 16) >= 1625 && levelForNits(140 << 16) <= 1630, "140 nits maps to ~1628 in exponential mode");
    // Exact blc2 hardware 5-point checkpoints (15000, 39033, 139701, 264292, 500000 mNits).
    check(milliNitsForLevel(892) == 15000 && milliNitsForLevel(1207) == 39033 &&
          milliNitsForLevel(1627) == 139701 && milliNitsForLevel(1837) == 264292 &&
          milliNitsForLevel(2047) == 500000, "exact blc2 5-point millinits");
    const int nits[] = {0, 15, 20, 39, 50, 100, 140, 265, 500};
    for (int value : nits) printf("%d nits -> level %u\n", value, levelForNits(value << 16));
#else
    check(kMinNits == 2 && kMidNits == 140 && kMaxNits == 500 && kMaxLevel == 2047,
          "preserved iPadOS curve endpoints");
    check(levelForNits(INT32_MIN) == 0, "iPadOS negative request stays off");
    check(levelForNits(0) == 0, "iPadOS zero request stays off");
    check(levelForNits(INT32_MAX) == 2047, "iPadOS oversized request clamps");
    for (int32_t fixed = 1; fixed <= (501 << 16); fixed += 257) {
        const uint64_t scale = 500ULL << 16;
        const uint64_t scaled = ((uint64_t)fixed * 2047 + scale / 2) / scale;
        const uint32_t original = scaled < 1 ? 1 : scaled > 2047 ? 2047 : (uint32_t)scaled;
        check(levelForNits(fixed) == original, "iPadOS request matches previous proportional mapping");
    }
    for (uint32_t level = 0; level <= 2047; ++level)
        check(milliNitsForLevel(level) == (uint64_t)level * 500000 / 2047,
              "iPadOS readback stays unchanged");
#endif
    printf("PASS: %u backlight curve checks\n", checks);
}
'''.replace('CONSTANTS', constants).replace('FUNCTIONS', function('milliNitsForLevel') + '\n' + function('levelForNits'))

for marker in ('kIOMessageSystemWillNotSleep', 'sheng_backlight_lpm_scale', 'sheng_backlight_policy_refresh'):
    if marker not in source:
        raise SystemExit(f'FAIL: AppleARMBacklight.cpp lacks {marker!r}')

with tempfile.TemporaryDirectory() as tmp:
    test = Path(tmp) / 'backlight-curve-host.cpp'
    test.write_text(program)
    for name, flags in [('macos', ['-DXNU_TARGET_OS_OSX=1']), ('ipados', ['-DXNU_TARGET_OS_OSX=0']), ('unset', [])]:
        exe = Path(tmp) / ('backlight-curve-' + name)
        subprocess.run(['c++', '-std=c++17', '-Wall', '-Wextra', '-Werror', '-O1', '-g',
                        '-fsanitize=address,undefined', '-I', str(PACKAGE), *flags, str(test), '-o', str(exe)], check=True)
        result = subprocess.run([str(exe)], capture_output=True, text=True)
        sys.stderr.write(result.stderr)
        print(name + ':\n' + result.stdout.strip())
        if result.returncode:
            raise SystemExit('FAIL: backlight curve host tests (' + name + ')')
print('PASS: backlight curve host tests')
