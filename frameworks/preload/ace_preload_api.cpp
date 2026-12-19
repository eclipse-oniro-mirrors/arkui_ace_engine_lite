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

#include "ace_preload_api.h"
#include "bytecode_cache_config.h"
#include "preload_resource.h"
#include "preload_task_adapter.h"
#include "ace_log.h"

/** Max time (ms) to wait for a still-loading preload task to reach SUSPENDED. */
static const int RESUME_WAIT_TIMEOUT_MS = 2000;

bool AcePreloadInit(void)
{
    if (!BCCacheConfigLoad()) {
        HILOG_ERROR(HILOG_MODULE_ACE, "AcePreloadInit: failed to load config");
        return false;
    }
    const BCCacheConfig *cfg = BCCacheConfigGetInstance();
    // Note: BytecodeCache::SetMaxSize() is called by JsAppEnvironment
    // when ACE initializes (app process), not here.
    // This is because libace_preload.so must not depend on libace_lite.so
    // to avoid load-order issues during early boot.
    HILOG_INFO(HILOG_MODULE_ACE, "AcePreloadInit: apps=%d, maxCachedPages=%d, idleInterval=%ds, idleThreshold=%ds",
               cfg->preloadAppCount, cfg->maxCachedPages, cfg->idleCheckInterval, cfg->idleThreshold);
    /* heapMode and staticHeapCount are build-time hints only.
     * Actual JERRY_SYSTEM_ALLOCATOR is set in engine.gni at build time.
     * Log for reference; no runtime action. */
    HILOG_INFO(HILOG_MODULE_ACE, "heapMode=%d (build-time hint), staticHeapCount=%d (build-time hint)",
               cfg->heapMode, cfg->staticHeapCount);
    return true;
}

int AcePreloadGetTargetCount(void)
{
    const BCCacheConfig *cfg = BCCacheConfigGetInstance();
    return cfg ? cfg->preloadAppCount : 0;
}

const char *AcePreloadGetTargetAt(int index)
{
    const BCCacheConfig *cfg = BCCacheConfigGetInstance();
    if (cfg == nullptr || index < 0 || index >= cfg->preloadAppCount) {
        return nullptr;
    }
    return cfg->preloadApps[index].bundleName;
}

int AcePreloadGetIdleInterval(void)
{
    const BCCacheConfig *cfg = BCCacheConfigGetInstance();
    return (cfg != nullptr && cfg->idleCheckInterval > 0) ? cfg->idleCheckInterval : BC_DEFAULT_IDLE_CHECK_INTERVAL;
}

int AcePreloadGetIdleThreshold(void)
{
    const BCCacheConfig *cfg = BCCacheConfigGetInstance();
    return (cfg != nullptr && cfg->idleThreshold > 0) ? cfg->idleThreshold : BC_DEFAULT_IDLE_THRESHOLD;
}

int AcePreloadGetHeapMode(void)
{
    const BCCacheConfig *cfg = BCCacheConfigGetInstance();
    return (cfg != nullptr && cfg->heapMode > 0) ? cfg->heapMode : BC_DEFAULT_HEAP_MODE;
}

int AcePreloadGetStaticHeapCount(void)
{
    const BCCacheConfig *cfg = BCCacheConfigGetInstance();
    return (cfg != nullptr && cfg->staticHeapCount > 0) ? cfg->staticHeapCount : BC_DEFAULT_STATIC_HEAP_COUNT;
}

int AcePreloadGetPageCount(const char *bundleName)
{
    const PreloadAppConfig *appCfg = BCCacheConfigFindApp(bundleName);
    return appCfg ? appCfg->preloadPageCount : 0;
}

const char *AcePreloadGetPageAt(const char *bundleName, int index)
{
    const PreloadAppConfig *appCfg = BCCacheConfigFindApp(bundleName);
    if (appCfg == nullptr || index < 0 || index >= appCfg->preloadPageCount) {
        return nullptr;
    }
    return appCfg->preloadPages[index];
}

int AcePreloadGetPreloadMode(const char *bundleName)
{
    const PreloadAppConfig *appCfg = BCCacheConfigFindApp(bundleName);
    return appCfg ? appCfg->preloadMode : BC_PRELOAD_MODE_APP_ONLY;
}

bool AceIsAppPreloaded(const char *bundleName)
{
    return PreloadTaskAdapterIsRegistered(bundleName);
}

bool AceIsAppSuspended(const char *bundleName)
{
    return PreloadTaskAdapterIsSuspended(bundleName);
}

bool AceResumePreloadedApp(const char *bundleName)
{
    if (PreloadTaskAdapterIsSuspended(bundleName)) {
        return PreloadTaskAdapterResume(bundleName);
    }
    if (PreloadTaskAdapterIsResumed(bundleName)) {
        // The preload lifecycle ended at the resume: the app is running
        // normally and never re-enters the suspend handshake, so waiting
        // could only burn the full timeout and unregister. Decline the
        // fast path; the caller falls back to the standard start path.
        HILOG_INFO(HILOG_MODULE_ACE, "AceResumePreloadedApp: %s already resumed", bundleName);
        return false;
    }
    if (PreloadTaskAdapterIsRegistered(bundleName)) {
        HILOG_INFO(HILOG_MODULE_ACE, "AceResumePreloadedApp: %s still loading, waiting", bundleName);
        if (PreloadTaskAdapterWaitForSuspend(bundleName, RESUME_WAIT_TIMEOUT_MS)) {
            return PreloadTaskAdapterResume(bundleName);
        }
        HILOG_ERROR(HILOG_MODULE_ACE, "AceResumePreloadedApp: %s preload timeout", bundleName);
        // Release the app before unregistering. If the app already reached the
        // suspend point its open(fifo, O_RDONLY) is blocking on the FIFO inode;
        // unregistering would unlink the only remaining name of that inode and no
        // later Resume could reach it — the app would hang forever and its bundle
        // could not start again this boot. A successful release keeps the RESUMED
        // state: the app continues its normal start, and the caller's standard
        // path takes over through the existing app record. On failure (no reader
        // yet) the app has not reached the suspend point, so unregistering is safe.
        if (PreloadTaskAdapterResume(bundleName)) {
            HILOG_INFO(HILOG_MODULE_ACE, "AceResumePreloadedApp: %s released on timeout", bundleName);
            return false;
        }
        PreloadTaskAdapterUnregister(bundleName);
        return false;
    }
    return false;
}

bool AcePreloadRegister(const char *bundleName)
{
    return PreloadTaskAdapterRegister(bundleName);
}

static bool g_launching = false;
void AcePreloadSetLaunching(bool launching)
{
    g_launching = launching;
}

bool AcePreloadIsLaunching(void)
{
    return g_launching;
}

void AcePreloadUnregister(const char *bundleName)
{
    PreloadTaskAdapterUnregister(bundleName);
}

void AcePreloadCleanupAll(void)
{
    PreloadTaskAdapterCleanupAll();
}

bool AcePreloadResourceOk(void)
{
    return PreloadResourceOk();
}
