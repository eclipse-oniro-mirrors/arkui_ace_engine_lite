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

#ifndef OHOS_ACE_PRELOAD_API_H
#define OHOS_ACE_PRELOAD_API_H

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * ACE preload API for ability_lite.
 *
 * Design:
 * - ability_lite calls AcePreloadInit() at boot to load config
 * - ability_lite calls AcePreloadGetTargetCount() / AcePreloadGetTargetAt(i)
 *   to iterate target app list, then calls appspawn to create App task
 * - ability_lite calls AceIsAppPreloaded(bundleName) when user clicks an app
 *   to decide: resume preloaded task or start normally
 * - ability_lite calls AceResumePreloadedApp(bundleName) to resume the task
 *
 * Note: ability_lite does NOT directly call jerry_init or LoadSnapshot.
 *       Those happen inside the App task created by appspawn.
 */

/**
 * @brief Initialize preload subsystem. Reads config, sets cache size.
 *        Called once at system startup by ability_lite.
 * @return true if config loaded successfully.
 */
bool AcePreloadInit(void);

/**
 * @brief Get number of target apps in config.
 */
int AcePreloadGetTargetCount(void);

/**
 * @brief Get bundle name of target app at index i.
 * @return bundle name string, or NULL if index out of range.
 */
const char *AcePreloadGetTargetAt(int index);

/**
 * @brief Get idle check interval (seconds) from config.
 *        Used by ability_lite's idle detection timer.
 * @return interval in seconds (default 30).
 */
int AcePreloadGetIdleInterval(void);

/**
 * @brief Get idle threshold (seconds) from config.
 *        User must be idle for this duration before preload triggers.
 * @return threshold in seconds (default 10).
 */
int AcePreloadGetIdleThreshold(void);

/**
 * @brief Get heap mode from config (build-time hint only).
 *        1=all static, 2=mixed (first N static, rest dynamic), 3=all dynamic.
 *        Note: This is a READ-ONLY hint from config file.
 *        Actual JERRY_SYSTEM_ALLOCATOR is determined at BUILD TIME
 *        in third_party/jerryscript/engine.gni.
 *        The config value is for documentation and build script reference only.
 * @return heap mode (default 2).
 */
int AcePreloadGetHeapMode(void);

/**
 * @brief Get static heap count from config (build-time hint only).
 *        In mixed mode (heapMode=2), first N apps use static heap.
 *        Note: This is a READ-ONLY hint. Runtime cannot switch heap allocator.
 * @return static heap count (default 1).
 */
int AcePreloadGetStaticHeapCount(void);

/**
 * @brief Get number of preload page paths for the given app.
 * @param bundleName The bundle name to look up.
 * @return page count (default 0).
 */
int AcePreloadGetPageCount(const char *bundleName);

/**
 * @brief Get preload page path at index for the given app.
 * @param bundleName The bundle name to look up.
 * @return page path string, or NULL if out of range.
 */
const char *AcePreloadGetPageAt(const char *bundleName, int index);

/**
 * @brief Get preload mode for the given app.
 *        1=app.js only, 2=app.js + configured pages.
 * @param bundleName The bundle name to look up.
 * @return preload mode (default 1).
 */
int AcePreloadGetPreloadMode(const char *bundleName);

/**
 * @brief Check if an app was preloaded and is suspended (bytecode loaded, waiting).
 *        Called by ability_lite when user clicks an app.
 * @return true if preload task exists and is suspended.
 */
bool AceIsAppPreloaded(const char *bundleName);

/**
 * @brief Check if an app's preload task is suspended (fully loaded, waiting for resume).
 *        Called by ability_lite's StartAbility resume fast-path (Hook #1) to decide
 *        whether to resume the suspended task. Unlike AceIsAppPreloaded (which returns
 *        true for any registered state including REGISTERED/LOADING), this only returns
 *        true when SUSPENDED — so the preload's OWN StartAbility (still REGISTERED)
 *        does NOT trigger the resume path.
 * @return true if the preload task is suspended and ready to resume.
 */
bool AceIsAppSuspended(const char *bundleName);

/**
 * @brief Resume a preloaded app task (user clicked the app).
 *        Called by ability_lite when user launches a preloaded app.
 * @return true if a suspended preload task was found and resumed.
 */
bool AceResumePreloadedApp(const char *bundleName);

/**
 * @brief Register an app for preload (before creating the preload task).
 *        Called by ability_lite's PreloadManager before StartAbility.
 */
bool AcePreloadRegister(const char *bundleName);

/**
 * @brief Set/clear the "preload launching" flag.
 *        Reserved for the single-process (LiteOS-M) variant: there the
 *        preload's own StartAbility goes through the same launch entry as
 *        user clicks, so the flag tells that entry to skip the resume
 *        fast-path (which would otherwise deadlock: resume-waits-for-suspend
 *        that never happens because the resume intercepted the create).
 *        Unwired on the Linux path — the preload task is created through
 *        AbilityWorker::StartAbilityForPreload, which runs the start task
 *        directly and never passes through the hook, so the flag has no
 *        caller there.
 */
void AcePreloadSetLaunching(bool launching);
bool AcePreloadIsLaunching(void);

/**
 * @brief Unregister a preload entry (on failure or cleanup).
 *        Called by ability_lite's PreloadManager when StartAbility fails.
 */
void AcePreloadUnregister(const char *bundleName);

/**
 * @brief Clean up all stale preload state from previous boot.
 *        Called by ability_lite at ServiceInitialize.
 */
void AcePreloadCleanupAll(void);

/**
 * @brief resource gating: check whether system resources
 *        currently allow starting a new preload. Returns false when
 *        MemAvailable (/proc/meminfo) is below the configured memWatermarkKB
 *        or the CPU busy ratio (/proc/stat, window = time since the previous
 *        call) is above the configured cpuLoadThreshold — in that case the
 *        idle check defers preloading until resources recover.
 *        Both thresholds live in /etc/bytecode_cache_config.json; 0 disables
 *        the corresponding dimension; a failed probe never blocks preloading.
 *        The disabled build (stub) answers true — nothing preloads anyway.
 * @return true when preloading may proceed.
 */
bool AcePreloadResourceOk(void);

/**
 * @brief Check if the bytecode cache is full (no room for new entries).
 *        When full, PreloadManager should skip preloading new apps.
 *        Implementation in bytecode_cache.cpp (libace_lite).
 */
bool AceBytecodeCacheIsFull(void);

/**
 * @brief Clear all bytecode cache entries.
 *        Called by ability_lite's DeleteRecordInfo when force-killing an app
 *        that did not go through the normal DESTROY lifecycle.
 *        Implementation in bytecode_cache.cpp (libace_lite).
 */
void AceBytecodeCacheClear(void);

/**
 * @brief Reset stale FatalHandler flags from a previous app that may have
 *        been force-killed without going through TransferToDestroy.
 *        Clears isExiting_ so async work dispatch doesn't reject with
 *        "app is exiting" on the next app.
 *        Implementation in bytecode_cache.cpp (libace_lite).
 */
void AceResetFatalFlags(void);

#ifdef __cplusplus
}
#endif

#endif
