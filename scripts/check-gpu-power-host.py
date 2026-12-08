#!/usr/bin/env python3
"""Host test for the gated GPU power observation sequence (GpuPowerBoard.h) and GPU sleep/DCVS invariants.

Run without the cross-compiler on PATH. A model test; nothing here touches hardware.
"""
import subprocess
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
PACKAGE = ROOT / 'kits/sheng' if (ROOT / 'kits/sheng').is_dir() else ROOT / 'package'

with tempfile.TemporaryDirectory() as tmp:
    exe = Path(tmp) / 'gpb'
    subprocess.run(['cc', '-std=c11', '-Wall', '-Wextra', '-Werror', '-O1', '-fsanitize=address,undefined',
                    '-I', str(PACKAGE), str(PACKAGE / 'GpuPowerBoardTests.c'), '-o', str(exe)], check=True)
    print(subprocess.run([str(exe)], check=True, capture_output=True, text=True).stdout.strip())

    llcc_exe = Path(tmp) / 'gpu_llcc_host'
    subprocess.run(['clang++', '-std=gnu++2b', '-Wall', '-Wextra', '-Werror', '-O2', '-g', '-fsanitize=address,undefined',
                    '-I', str(PACKAGE), str(PACKAGE / 'tests' / 'gpu_llcc_host.cpp'), '-o', str(llcc_exe)], check=True)
    print(subprocess.run([str(llcc_exe)], check=True, capture_output=True, text=True).stdout.strip())

# Verify GpuPowerProbe.cpp exports sleep quiesce, gates heartbeat MMIO during sleep, computes runtime DCVS config,
# and wires SM8550 GPU LLCC + DCVS CPUSS cap rollback in __DATA_CONST,__const.
probe = (PACKAGE / 'GpuPowerProbe.cpp').read_text()
required = [
    'extern "C" void sheng_gpu_sleep_quiesce(void)',
    'gpuVote(1u)',
    'sheng_gpu_dcvs_effective_config_ex(&baseCfg, powerMode, panelOff, thermLevel, activeGpuRender)',
    'sheng_gpu_dcvs_set_display_wake_mode(&baseCfg, displayWakeMode)',
    'sheng_gpu_dcvs_set_cpuss_thermal_cap(&baseCfg, bootArg(kArgCpussCap, 0) != 0)',
    'static const char kArgCpussCap[] GP_RO_CONST = "gpu-dcvs-cpuss-cap";',
    'static const char kArgGpuLlcc[] GP_RO_CONST = "gpu-llcc";',
    '#include "GpuLlcc.h"',
    'volatile uint32_t native_gpu_llcc[SHENG_LLCC_TEL_COUNT];',
    'gpuConfigureLlcc(restarting);',
    'gpuHwInit(true);',
    'SHENG_GPU_DISPLAY_WAKE_DESKTOP',
    'gDcvsDisplayWake = cfg.display_wake;',
    'sheng_gpu_dcvs_poll_ms(',
    'sheng_power_read_mode()',
    'native_legacy_panel_off',
    'sheng_thermal_pressure_level',
    'extern volatile int32_t native_keyboard_hid_stats[6] __attribute__((weak_import));',
    'bool sheng_sched_has_active_gpu_render(void) __attribute__((weak_import));',
    'static const char kArgHidBoost[] GP_RO_CONST = "gpu-dcvs-hid-boost";',
    'native_hid_input_events[4] + native_hid_input_events[5]',
    'static_cast<uint32_t>(native_keyboard_hid_stats[1])',
    'volatile uint32_t sheng_gpu_busy_pm;',
    '__atomic_store_n(&sheng_gpu_busy_pm, 0u, __ATOMIC_RELAXED);',
]
for needle in required:
    if needle not in probe:
        raise SystemExit(f'FAIL: GpuPowerProbe.cpp missing {needle!r}')

export = (PACKAGE / 'BootDiagExport.c').read_text()
for needle in ('extern volatile uint32_t native_gpu_llcc[16] __attribute__((weak_import));',
               'static const char f_llcc[] BL_DC_STR =',
               '[gpu llcc] en=%u gpu=%u htw=%u'):
    if needle not in export:
        raise SystemExit(f'FAIL: BootDiagExport.c missing {needle!r}')

hb_start = probe.index('void heartbeat() {')
hb_mmio = probe.index('gColdDevice.io.read32', hb_start)
hb_sleep = probe.index('sheng_system_sleeping', hb_start)
if not (hb_start < hb_sleep < hb_mmio):
    raise SystemExit('FAIL: heartbeat() must gate on sheng_system_sleeping before any GMU/GPU MMIO')

print('PASS: GpuPowerProbe sleep quiesce, heartbeat MMIO gating, GPU LLCC, and runtime DCVS wiring')

