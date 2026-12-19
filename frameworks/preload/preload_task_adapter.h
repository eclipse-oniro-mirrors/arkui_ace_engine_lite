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

#ifndef OHOS_ACELITE_PRELOAD_TASK_ADAPTER_H
#define OHOS_ACELITE_PRELOAD_TASK_ADAPTER_H

#include <cstdbool>
#include "preload_protocol.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * preload task state machine transport.
 *
 * One translation unit per kernel implements this interface (file-level
 * build selection, never in-function platform branches):
 *
 *   - platform/linux/preload_task_adapter_linux.cpp
 *       on-disk state registry + FIFO blocking (Linux / LiteOS-A, app and
 *       ability manager are different processes);
 *   - platform/liteos_m/preload_task_adapter_liteos_m.cpp (reserved)
 *       RAM state registry + kernel sync primitive (single address space).
 *
 * State transitions (see preload_protocol.h for the full contract):
 *   REGISTERED → LOADING → SUSPENDED → RESUMED → (unregistered on exit)
 *
 * - Register: the ability manager service calls before appspawn creates the task
 * - Suspend: App task calls after bytecode loaded, blocks until resume
 * - Resume: the ability manager service calls when user clicks the app
 * - WaitForSuspend: the ability manager service calls if user clicks before
 *   preload finishes loading
 */

bool PreloadTaskAdapterRegister(const char *bundleName);
bool PreloadTaskAdapterSuspend(const char *bundleName);
bool PreloadTaskAdapterResume(const char *bundleName);

/**
 * @brief Whether an app has a live preload entry.
 *        Accepts REGISTERED, SUSPENDED and RESUMED on purpose: an app that
 *        already resumed (RESUMED) is still "preloaded" and must not be
 *        preloaded again by the idle check.
 */
bool PreloadTaskAdapterIsRegistered(const char *bundleName);
bool PreloadTaskAdapterIsSuspended(const char *bundleName);

/**
 * @brief Whether the app was preloaded and has already been resumed.
 *        The suspend handshake is one-way: after Resume the app runs
 *        normally and never re-enters SUSPENDED, so a resume attempt on
 *        this state must not wait for it.
 */
bool PreloadTaskAdapterIsResumed(const char *bundleName);

/**
 * @brief Wait for a registered preload task to reach SUSPENDED state.
 *        Called by the ability manager service when user clicks an app
 *        that is registered but not yet suspended (preload still loading).
 *        Blocks until the task suspends or timeout.
 * @param bundleName The bundle name to wait for.
 * @param timeoutMs Max wait time in milliseconds (0 = no wait).
 * @return true if task is now suspended, false if timeout.
 */
bool PreloadTaskAdapterWaitForSuspend(const char *bundleName, int timeoutMs);

void PreloadTaskAdapterUnregister(const char *bundleName);

/**
 * @brief Remove all stale state files from previous boot.
 *        Called by the ability manager service in OnServiceInited before
 *        starting the idle timer.
 */
void PreloadTaskAdapterCleanupAll(void);

#ifdef __cplusplus
}
#endif

#endif // OHOS_ACELITE_PRELOAD_TASK_ADAPTER_H
