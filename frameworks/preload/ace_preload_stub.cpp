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

/**
 * FEAT-20260729-001: disabled-build implementation of the ACE preload API.
 *
 * Selected at BUILD time (frameworks/preload/BUILD.gn) when
 * ace_engine_lite_enable_app_preload is false. Every entry is
 * inert and answers with the same values the enabled implementation returns
 * for an empty /etc/bytecode_cache_config.json, so a caller written against
 * ace_preload_api.h behaves exactly like on a product without the feature.
 *
 * The engine cache wrappers (AceBytecodeCacheIsFull / AceBytecodeCacheClear /
 * AceResetFatalFlags) are intentionally NOT defined here: they are L1
 * primitives compiled unconditionally into libace_lite
 * (src/core/preload/bytecode_cache.cpp).
 */

bool AcePreloadInit(void)
{
    return false;
}

int AcePreloadGetTargetCount(void)
{
    return 0;
}

const char *AcePreloadGetTargetAt(int index)
{
    (void)index;
    return nullptr;
}

int AcePreloadGetIdleInterval(void)
{
    return BC_DEFAULT_IDLE_CHECK_INTERVAL;
}

int AcePreloadGetIdleThreshold(void)
{
    return BC_DEFAULT_IDLE_THRESHOLD;
}

int AcePreloadGetHeapMode(void)
{
    return BC_DEFAULT_HEAP_MODE;
}

int AcePreloadGetStaticHeapCount(void)
{
    return BC_DEFAULT_STATIC_HEAP_COUNT;
}

int AcePreloadGetPageCount(const char *bundleName)
{
    (void)bundleName;
    return 0;
}

const char *AcePreloadGetPageAt(const char *bundleName, int index)
{
    (void)bundleName;
    (void)index;
    return nullptr;
}

int AcePreloadGetPreloadMode(const char *bundleName)
{
    (void)bundleName;
    return BC_PRELOAD_MODE_APP_ONLY;
}

bool AceIsAppPreloaded(const char *bundleName)
{
    (void)bundleName;
    return false;
}

bool AceIsAppSuspended(const char *bundleName)
{
    (void)bundleName;
    return false;
}

bool AceResumePreloadedApp(const char *bundleName)
{
    (void)bundleName;
    return false;
}

bool AcePreloadRegister(const char *bundleName)
{
    (void)bundleName;
    return false;
}

void AcePreloadSetLaunching(bool launching)
{
    (void)launching;
}

bool AcePreloadIsLaunching(void)
{
    return false;
}

void AcePreloadUnregister(const char *bundleName)
{
    (void)bundleName;
}

void AcePreloadCleanupAll(void)
{
}

bool AcePreloadResourceOk(void)
{
    /* Disabled build: nothing is ever preloaded, so there is nothing to gate.
     * Keeping the answer true (not false) means a caller that ignores the
     * feature-gate cannot be wedged by the stub. */
    return true;
}
