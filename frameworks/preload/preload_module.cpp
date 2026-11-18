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

#include "preload_module.h"
#include "jerryscript.h"
#include "jsi.h"
#include "jsi/internal/jsi_internal.h"
#include "bytecode_cache.h"
#include "bytecode_cache_config.h"
#include "ace_log.h"
#include "js_async_work.h"
#include "js_fwk_common.h"
#include "js_app_environment.h"
#include "js_app_context.h"
#include <cstring>
#include <cstdio>

/** Upper bound for a preloaded page source/snapshot file (256 KB). */
static const long PRELOAD_PAGE_FILE_MAX_SIZE = 256 * 1024;

using namespace OHOS::ACELite;

namespace OHOS {
namespace ACELite {

static JSIValue InvokePreloadPage(const JSIValue thisVal, const JSIValue *args, uint8_t argsNum)
{
    return PreloadModule::PreloadPage(thisVal, args, argsNum);
}

void PreloadModule::Load()
{
    JSIValue global = JSI::GetGlobalObject();
    JSIValue appObj = JSI::CreateObject();
    JSIValue func = JSI::CreateFunction(InvokePreloadPage);
    JSI::SetNamedProperty(appObj, "preloadPage", func);
    JSI::SetNamedProperty(global, "$app", appObj);
    JSI::ReleaseValue(global);
    JSI::ReleaseValue(func);
    HILOG_INFO(HILOG_MODULE_ACE, "PreloadModule loaded");
}

struct PreloadWorkData {
    char path[BC_CACHE_MAX_PATH_LEN];
    uint8_t *buf;
    size_t len;
};

static void PreloadPageAsyncWork(void *data)
{
    if (data == nullptr) {
        return;
    }
    PreloadWorkData *workData = static_cast<PreloadWorkData *>(data);

    if (BytecodeCache::GetInstance()->Find(workData->path) != nullptr) {
        HILOG_INFO(HILOG_MODULE_ACE, "preloadPage: already cached %s", workData->path);
        ACE_FREE(workData->buf);
        ACE_FREE(workData);
        return;
    }

    bool isSnapshotMode = JsAppEnvironment::GetInstance()->IsSnapshotMode();
    if (isSnapshotMode) {
        JSIValue bytecode = JSI::LoadSnapshot(workData->buf, workData->len);
        if (bytecode == JSI::CreateUndefined()) {
            HILOG_ERROR(HILOG_MODULE_ACE, "preloadPage: LoadSnapshot failed for %s", workData->path);
            ACE_FREE(workData->buf);
            ACE_FREE(workData);
            return;
        }
        BytecodeCache::GetInstance()->Put(workData->path, reinterpret_cast<void *>(bytecode), true);
    } else {
        JSIValue ret = AS_JSI_VALUE(jerry_parse(reinterpret_cast<const jerry_char_t *>(workData->path),
                                                strlen(workData->path),
                                                reinterpret_cast<const jerry_char_t *>(workData->buf),
                                                workData->len, JERRY_PARSE_NO_OPTS));
        if (jerry_value_is_error(AS_JERRY_VALUE(ret))) {
            HILOG_ERROR(HILOG_MODULE_ACE, "preloadPage: ParseScript failed for %s", workData->path);
            ACE_FREE(workData->buf);
            ACE_FREE(workData);
            return;
        }
        BytecodeCache::GetInstance()->Put(workData->path, reinterpret_cast<void *>(ret), false);
    }

    HILOG_INFO(HILOG_MODULE_ACE, "preloadPage: cached %s (mode=%s)", workData->path,
               isSnapshotMode ? "snapshot" : "source");

    ACE_FREE(workData->buf);
    ACE_FREE(workData);
}

static uint8_t *ReadPageFile(const char *fullPath, size_t *outLen)
{
    FILE *fp = fopen(fullPath, "rb");
    if (fp == nullptr) {
        HILOG_ERROR(HILOG_MODULE_ACE, "preloadPage: cannot open %s", fullPath);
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
    if (fileSize <= 0 || fileSize > PRELOAD_PAGE_FILE_MAX_SIZE) {
        (void)fclose(fp);
        return nullptr;
    }
    uint8_t *buf = static_cast<uint8_t *>(ace_malloc(fileSize));
    if (buf == nullptr) {
        (void)fclose(fp);
        return nullptr;
    }
    size_t readLen = fread(buf, 1, fileSize, fp);
    (void)fclose(fp);
    if (readLen != static_cast<size_t>(fileSize)) {
        ACE_FREE(buf);
        return nullptr;
    }
    *outLen = readLen;
    return buf;
}

// FEAT-20260729-001: resolve a JS-side page path to the full on-disk path —
// suffix by snapshot/source mode, then RelocateJSSourceFilePath (same as
// Eval uses). Returns nullptr on any failure; the caller owns the buffer.
static char *ResolvePageFullPath(const char *path)
{
    // Determine file suffix based on snapshot/source mode
    bool isSnapshotMode = JsAppEnvironment::GetInstance()->IsSnapshotMode();
    const char *suffix = isSnapshotMode ? ".bc" : ".js";

    // Build page file name with suffix (e.g., "pages/cashier/cashier.bc")
    char pageFileName[BC_CACHE_MAX_PATH_LEN];
    if (snprintf_s(pageFileName, sizeof(pageFileName), sizeof(pageFileName), "%s%s", path, suffix) < 0) {
        return nullptr;
    }

    // Build full path using RelocateJSSourceFilePath (same as Eval uses)
    const char *abilityPath = JsAppContext::GetInstance()->GetCurrentAbilityPath();
    if (abilityPath == nullptr) {
        HILOG_ERROR(HILOG_MODULE_ACE, "preloadPage: abilityPath is null");
        return nullptr;
    }
    char *fullPath = RelocateJSSourceFilePath(abilityPath, pageFileName);
    if (fullPath == nullptr) {
        HILOG_ERROR(HILOG_MODULE_ACE, "preloadPage: cannot relocate path for %s", pageFileName);
        return nullptr;
    }
    return fullPath;
}

JSIValue PreloadModule::PreloadPage(const JSIValue thisVal, const JSIValue *args, uint8_t argsNum)
{
    if (argsNum < 1) {
        HILOG_ERROR(HILOG_MODULE_ACE, "preloadPage: requires 1 argument (page path)");
        return JSI::CreateUndefined();
    }

    char *path = JSI::ValueToString(args[0]);
    if (path == nullptr || strlen(path) == 0) {
        HILOG_ERROR(HILOG_MODULE_ACE, "preloadPage: invalid path");
        return JSI::CreateUndefined();
    }

    char *fullPath = ResolvePageFullPath(path);
    if (fullPath == nullptr) {
        ACE_FREE(path);
        return JSI::CreateUndefined();
    }

    // Read file content
    size_t contentLen = 0;
    uint8_t *buf = ReadPageFile(fullPath, &contentLen);
    if (buf == nullptr) {
        ACE_FREE(fullPath);
        ACE_FREE(path);
        return JSI::CreateUndefined();
    }

    // Dispatch async work
    PreloadWorkData *workData = static_cast<PreloadWorkData *>(ace_malloc(sizeof(PreloadWorkData)));
    if (workData == nullptr) {
        ACE_FREE(buf);
        ACE_FREE(fullPath);
        ACE_FREE(path);
        return JSI::CreateUndefined();
    }
    memset_s(workData, sizeof(PreloadWorkData), 0, sizeof(PreloadWorkData));
    strncpy_s(workData->path, sizeof(workData->path), fullPath, sizeof(workData->path) - 1);
    workData->buf = buf;
    workData->len = contentLen;

    JsAsyncWork::DispatchAsyncWork(PreloadPageAsyncWork, workData);

    HILOG_INFO(HILOG_MODULE_ACE, "preloadPage: dispatched for %s", fullPath);

    ACE_FREE(fullPath);
    ACE_FREE(path);
    return JSI::CreateUndefined();
}

} // namespace ACELite
} // namespace OHOS
