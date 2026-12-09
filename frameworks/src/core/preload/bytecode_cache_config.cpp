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

#include "bytecode_cache_config.h"
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include "cJSON.h"
#include "securec.h"

/*
 * FEAT-20260729-001 (HQ2): compiled-in default config used only when the
 * runtime config file is absent. Deliberately EMPTY: the runtime file
 * /etc/bytecode_cache_config.json (shipped by the product vendor layer) is
 * the single source of truth for preload targets — a missing file means the
 * preload feature stays completely inert (no target apps). This keeps the
 * shared ace layer free of any product-specific defaults.
 */
static const char BC_DEFAULT_CONFIG[] = "{}";

/** Upper bound for the runtime config file: a sane config is a few KB. */
static const long BC_CONFIG_FILE_MAX_SIZE = 64 * 1024;

static BCCacheConfig g_config = {};
static bool g_loaded = false;

static char *ReadFileContent(const char *path, long *outLen)
{
    FILE *fp = fopen(path, "rb");
    if (fp == nullptr) {
        return nullptr;
    }
    if (fseek(fp, 0, SEEK_END) != 0) {
        (void)fclose(fp);
        return nullptr;
    }
    long fileSize = ftell(fp);
    if (fseek(fp, 0, SEEK_SET) != 0) {
        (void)fclose(fp);
        return nullptr;
    }
    if (fileSize <= 0 || fileSize > BC_CONFIG_FILE_MAX_SIZE) {
        (void)fclose(fp);
        return nullptr;
    }
    char *buf = static_cast<char *>(malloc(fileSize + 1));
    if (buf == nullptr) {
        (void)fclose(fp);
        return nullptr;
    }
    size_t readLen = fread(buf, 1, fileSize, fp);
    (void)fclose(fp);
    if (readLen != static_cast<size_t>(fileSize)) {
        free(buf);
        return nullptr;
    }
    buf[fileSize] = '\0';
    *outLen = fileSize;
    return buf;
}

static cJSON *ParseConfigRoot()
{
    long fileLen = 0;
    char *content = ReadFileContent(BC_CACHE_CONFIG_PATH, &fileLen);
    if (content == nullptr) {
        content = strdup(BC_DEFAULT_CONFIG);
        fileLen = strlen(content);
    }
    cJSON *root = cJSON_Parse(content);
    free(content);
    return root;
}

static bool ParsePreloadApp(cJSON *appObj, PreloadAppConfig *appCfg)
{
    cJSON *bundleName = cJSON_GetObjectItem(appObj, "bundleName");
    if (bundleName == nullptr || !cJSON_IsString(bundleName)) {
        return false;
    }
    strncpy_s(appCfg->bundleName, BC_CACHE_MAX_NAME_LEN, bundleName->valuestring,
              BC_CACHE_MAX_NAME_LEN - 1);

    appCfg->preloadMode = BC_PRELOAD_MODE_APP_ONLY;
    cJSON *mode = cJSON_GetObjectItem(appObj, "preloadMode");
    if (mode != nullptr && cJSON_IsNumber(mode)) {
        appCfg->preloadMode = mode->valueint;
    }

    cJSON *pages = cJSON_GetObjectItem(appObj, "preloadPages");
    if (pages != nullptr && cJSON_IsArray(pages)) {
        int pageCount = cJSON_GetArraySize(pages);
        if (pageCount > BC_CACHE_MAX_PAGES) {
            pageCount = BC_CACHE_MAX_PAGES;
        }
        for (int j = 0; j < pageCount; j++) {
            cJSON *pageItem = cJSON_GetArrayItem(pages, j);
            if (pageItem != nullptr && cJSON_IsString(pageItem)) {
                strncpy_s(appCfg->preloadPages[appCfg->preloadPageCount], BC_CACHE_MAX_PATH_LEN,
                          pageItem->valuestring, BC_CACHE_MAX_PATH_LEN - 1);
                appCfg->preloadPageCount++;
            }
        }
    }
    return true;
}

static void ParseGlobalFields(cJSON *root)
{
    cJSON *heapMode = cJSON_GetObjectItem(root, "heapMode");
    if (heapMode != nullptr && cJSON_IsNumber(heapMode)) {
        g_config.heapMode = heapMode->valueint;
    }
    cJSON *staticCount = cJSON_GetObjectItem(root, "staticHeapCount");
    if (staticCount != nullptr && cJSON_IsNumber(staticCount)) {
        g_config.staticHeapCount = staticCount->valueint;
    }
    cJSON *maxPages = cJSON_GetObjectItem(root, "maxCachedPages");
    if (maxPages != nullptr && cJSON_IsNumber(maxPages)) {
        g_config.maxCachedPages = maxPages->valueint;
    }
    if (g_config.maxCachedPages > BC_CACHE_MAX_TARGETS) {
        g_config.maxCachedPages = BC_CACHE_MAX_TARGETS;
    }
    cJSON *idleInterval = cJSON_GetObjectItem(root, "idleCheckInterval");
    if (idleInterval != nullptr && cJSON_IsNumber(idleInterval)) {
        g_config.idleCheckInterval = idleInterval->valueint;
    }
    cJSON *idleThresh = cJSON_GetObjectItem(root, "idleThreshold");
    if (idleThresh != nullptr && cJSON_IsNumber(idleThresh)) {
        g_config.idleThreshold = idleThresh->valueint;
    }
    cJSON *memWatermark = cJSON_GetObjectItem(root, "memWatermarkKB");
    if (memWatermark != nullptr && cJSON_IsNumber(memWatermark)) {
        g_config.memWatermarkKB = memWatermark->valueint;
    }
    if (g_config.memWatermarkKB < 0) {
        g_config.memWatermarkKB = 0; /* negative would mean "always block" */
    }
    cJSON *cpuThreshold = cJSON_GetObjectItem(root, "cpuLoadThreshold");
    if (cpuThreshold != nullptr && cJSON_IsNumber(cpuThreshold)) {
        g_config.cpuLoadThreshold = cpuThreshold->valueint;
    }
    if (g_config.cpuLoadThreshold < 0) {
        g_config.cpuLoadThreshold = 0;
    }
    if (g_config.cpuLoadThreshold > 100) {
        g_config.cpuLoadThreshold = 100;
    }
}

bool BCCacheConfigLoad()
{
    if (g_loaded) {
        return true;
    }
    cJSON *root = ParseConfigRoot();
    if (root == nullptr) {
        return false;
    }

    memset_s(&g_config, sizeof(g_config), 0, sizeof(g_config));
    g_config.maxCachedPages = BC_DEFAULT_MAX_CACHED_PAGES;
    if (g_config.maxCachedPages > BC_CACHE_MAX_TARGETS) {
        g_config.maxCachedPages = BC_CACHE_MAX_TARGETS;
    }
    g_config.heapMode = BC_DEFAULT_HEAP_MODE;
    g_config.staticHeapCount = BC_DEFAULT_STATIC_HEAP_COUNT;
    g_config.idleCheckInterval = BC_DEFAULT_IDLE_CHECK_INTERVAL;
    g_config.idleThreshold = BC_DEFAULT_IDLE_THRESHOLD;
    g_config.memWatermarkKB = BC_DEFAULT_MEM_WATERMARK_KB;
    g_config.cpuLoadThreshold = BC_DEFAULT_CPU_LOAD_THRESHOLD;

    cJSON *preloadApps = cJSON_GetObjectItem(root, "preloadApps");
    if (preloadApps != nullptr && cJSON_IsArray(preloadApps)) {
        int count = cJSON_GetArraySize(preloadApps);
        if (count > BC_CACHE_MAX_TARGETS) {
            count = BC_CACHE_MAX_TARGETS;
        }
        for (int i = 0; i < count; i++) {
            cJSON *appObj = cJSON_GetArrayItem(preloadApps, i);
            if (appObj == nullptr) {
                continue;
            }
            PreloadAppConfig *appCfg = &g_config.preloadApps[g_config.preloadAppCount];

            if (ParsePreloadApp(appObj, appCfg)) {
                g_config.preloadAppCount++;
            }
        }
    }

    ParseGlobalFields(root);
    cJSON_Delete(root);
    g_loaded = true;
    return true;
}

const BCCacheConfig *BCCacheConfigGetInstance()
{
    if (!g_loaded) {
        BCCacheConfigLoad();
    }
    return &g_config;
}

const PreloadAppConfig *BCCacheConfigFindApp(const char *bundleName)
{
    if (bundleName == nullptr) {
        return nullptr;
    }
    const BCCacheConfig *cfg = BCCacheConfigGetInstance();
    for (int i = 0; i < cfg->preloadAppCount; i++) {
        if (strcmp(cfg->preloadApps[i].bundleName, bundleName) == 0) {
            return &cfg->preloadApps[i];
        }
    }
    return nullptr;
}
