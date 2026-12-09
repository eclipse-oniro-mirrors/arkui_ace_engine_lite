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

#ifndef OHOS_ACELITE_BYTECODE_CACHE_CONFIG_H
#define OHOS_ACELITE_BYTECODE_CACHE_CONFIG_H

#include <cstdint>

#ifdef __cplusplus
extern "C" {
#endif

#define BC_CACHE_CONFIG_PATH "/etc/bytecode_cache_config.json"
#define BC_CACHE_MAX_TARGETS 8
#define BC_CACHE_MAX_NAME_LEN 64
#define BC_CACHE_MAX_PATH_LEN 128
#define BC_CACHE_MAX_PAGES 5

/*
 * Preload mode values ("preloadMode" field of bytecode_cache_config.json):
 *  - APP_ONLY: preload the app entry (app.js/app.bc) only;
 *  - WITH_PAGES: app entry plus the configured pages;
 *  - RUN_AND_CACHE: parse and run the script during preload and cache the
 *    result (fastest resume, the preload-phase run is a warm-up).
 */
#define BC_PRELOAD_MODE_APP_ONLY 1
#define BC_PRELOAD_MODE_WITH_PAGES 2
#define BC_PRELOAD_MODE_RUN_AND_CACHE 3

/*
 * Compiled-in defaults used when the runtime config file is absent or a
 * field is missing (BCCacheConfigLoad and the disabled-build stub must
 * answer with exactly these values).
 */
#define BC_DEFAULT_MAX_CACHED_PAGES 3
#define BC_DEFAULT_HEAP_MODE 2
#define BC_DEFAULT_STATIC_HEAP_COUNT 1
#define BC_DEFAULT_IDLE_CHECK_INTERVAL 30
#define BC_DEFAULT_IDLE_THRESHOLD 10

/*
 * FEAT-20260729-001 resource-gating defaults. memWatermarkKB is calibrated
 * for the ipcamera Linux-visible RAM class (~116MB after the media mmz
 * reservation): 32MB ≈ 1/4 of MemTotal. Set 0 in the config file to disable
 * the corresponding dimension.
 */
#define BC_DEFAULT_MEM_WATERMARK_KB 32768
#define BC_DEFAULT_CPU_LOAD_THRESHOLD 80

typedef struct {
    /* App bundle name */
    char bundleName[BC_CACHE_MAX_NAME_LEN];
    /* Preload mode: BC_PRELOAD_MODE_APP_ONLY / WITH_PAGES / RUN_AND_CACHE */
    int preloadMode;
    /* Page paths to preload during suspend phase (WITH_PAGES and above only) */
    char preloadPages[BC_CACHE_MAX_PAGES][BC_CACHE_MAX_PATH_LEN];
    int preloadPageCount;
} PreloadAppConfig;

typedef struct {
    /* Preload app configurations (merged targetApps + preloadPages + preloadMode) */
    PreloadAppConfig preloadApps[BC_CACHE_MAX_TARGETS];
    int preloadAppCount;
    /* Heap allocation mode: 1=all static, 2=mixed, 3=all dynamic (build-time hint) */
    int heapMode;
    /* In mixed mode (heapMode=2), first N apps use static heap.
     * Build-time hint only, same limitation as heapMode. */
    int staticHeapCount;
    /* Max cached pages for LRU eviction (must not exceed BC_CACHE_MAX_TARGETS) */
    int maxCachedPages;
    /* Idle detection timer interval in seconds (default 30) */
    int idleCheckInterval;
    /* User idle threshold in seconds — user must be idle this long before idle preload triggers (default 10) */
    int idleThreshold;
    /* FEAT-20260729-001: resource gating — defer preloading new apps while
     * MemAvailable (/proc/meminfo, includes reclaimable caches) stays below
     * this watermark, in KB. 0 disables the memory gate. */
    int memWatermarkKB;
    /* FEAT-20260729-001: resource gating — defer preloading new apps while
     * the CPU busy ratio (aggregate first line of /proc/stat, differential
     * between two idle checks) is above this threshold, in percent (1-100).
     * 0 disables the CPU gate. */
    int cpuLoadThreshold;
} BCCacheConfig;

const BCCacheConfig *BCCacheConfigGetInstance();
bool BCCacheConfigLoad();
const PreloadAppConfig *BCCacheConfigFindApp(const char *bundleName);

#ifdef __cplusplus
}
#endif

#endif
