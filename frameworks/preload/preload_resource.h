/*
 * Copyright (c) 2026 Huawei Device Co., Ltd.
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 * http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

#ifndef OHOS_ACELITE_PRELOAD_RESOURCE_H
#define OHOS_ACELITE_PRELOAD_RESOURCE_H

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * FEAT-20260729-001: resource gating for the app preload feature.
 *
 * This product (small system, ipcamera profile) ships no memory management
 * service: memmgr is not compiled into the product and the kernel defconfig
 * disables both PSI and MEMCG, so there is no system event to subscribe to.
 * The preload pipeline therefore polls the standard procfs interfaces itself:
 *
 *   - memory: MemAvailable from /proc/meminfo (free + reclaimable caches,
 *     i.e. the amount applications can actually allocate; NOT MemFree, which
 *     ignores page cache);
 *   - CPU: the aggregated first line of /proc/stat, busy ratio computed
 *     differentially between two calls. /proc/loadavg is deliberately NOT
 *     used: it counts D-state waiters, and on this media-pipeline product it
 *     idles around 10 while the CPU is 98% free — as a percentage it is
 *     structurally meaningless.
 *
 * Thresholds come from /etc/bytecode_cache_config.json (memWatermarkKB /
 * cpuLoadThreshold, see bytecode_cache_config.h). A value of 0 disables the
 * corresponding dimension; a failed procfs read never blocks preloading
 * (probe failure must not disable the feature).
 *
 * One TU per kernel like preload_task_adapter: only the Linux implementation
 * exists so far (Linux /proc); a liteos_m backend would answer true and is
 * reserved for the L0 port.
 */

/**
 * @brief Memory-only gate: true when MemAvailable is above the configured
 *        watermark, or the gate is disabled, or the probe failed.
 *        Cheap and stateless — safe to call before every preloaded page.
 */
bool PreloadResourceMemOk(void);

/**
 * @brief Full resource gate for the periodic idle check: memory watermark
 *        plus CPU busy ratio over the window since the previous call.
 *        The first call only establishes the sampling baseline (answers
 *        true); the intended cadence is the idle-check interval, so the
 *        window is seconds wide. Not intended for tight loops: the CPU
 *        window degenerates when calls are too close together.
 *        Emits exactly one INFO telemetry line per call — measured values,
 *        thresholds and the verdict — so the gate is observable on every
 *        idle cycle, not only in the rounds where it blocks a preload.
 */
bool PreloadResourceOk(void);

#ifdef __cplusplus
}
#endif

#endif /* OHOS_ACELITE_PRELOAD_RESOURCE_H */
