/*
 * Copyright (c) 2026 Huawei Device Co., Ltd.
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

#include "native_module_loader.h"

#include <dirent.h>
#include <dlfcn.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "ace_log.h"
#include "ace_mem_base.h"
#include "jsi_module_registry.h"
#include "securec.h"

namespace OHOS {
namespace ACELite {
namespace {
constexpr char ASSET_JS_PATH[] = "/assets/js/";
constexpr char SHARED_LIBS_PATH[] = "shared_libs";
}

NativeModuleLoader* NativeModuleLoader::GetInstance()
{
    static NativeModuleLoader instance;
    return &instance;
}

NativeModuleLoader::~NativeModuleLoader()
{
    UnloadAll();
    ace_free(appCodePath_);
}

void NativeModuleLoader::SetAppCodePath(const char *abilityPath)
{
    UnloadAll();
    ace_free(appCodePath_);
    appCodePath_ = nullptr;
    if (abilityPath == nullptr) {
        return;
    }
    const char *assetPath = strstr(abilityPath, ASSET_JS_PATH);
    if (assetPath == nullptr) {
        HILOG_ERROR(HILOG_MODULE_ACE, "NativeModuleLoader: invalid ability path");
        return;
    }
    size_t length = static_cast<size_t>(assetPath - abilityPath);
    if ((length == 0) || (length >= PATH_MAX)) {
        return;
    }
    char codePath[PATH_MAX] = {0};
    if (memcpy_s(codePath, sizeof(codePath), abilityPath, length) != EOK) {
        return;
    }
    char resolvedPath[PATH_MAX] = {0};
    if (realpath(codePath, resolvedPath) == nullptr) {
        HILOG_ERROR(HILOG_MODULE_ACE, "NativeModuleLoader: app code path unavailable");
        return;
    }
    size_t resolvedLength = strlen(resolvedPath);
    appCodePath_ = static_cast<char *>(ace_malloc(resolvedLength + 1));
    if ((appCodePath_ == nullptr) ||
        (memcpy_s(appCodePath_, resolvedLength + 1, resolvedPath, resolvedLength + 1) != EOK)) {
        ace_free(appCodePath_);
        appCodePath_ = nullptr;
    }
}

bool NativeModuleLoader::ResolveCandidate(const char *candidate, char *resolvedPath, size_t resolvedSize) const
{
    char realCandidate[PATH_MAX] = {0};
    if ((candidate == nullptr) || (realpath(candidate, realCandidate) == nullptr)) {
        return false;
    }
    size_t rootLength = strlen(appCodePath_);
    if ((strncmp(realCandidate, appCodePath_, rootLength) != 0) || (realCandidate[rootLength] != '/')) {
        return false;
    }
    struct stat fileStatus = {};
    if ((stat(realCandidate, &fileStatus) != 0) || !S_ISREG(fileStatus.st_mode)) {
        return false;
    }
    return strcpy_s(resolvedPath, resolvedSize, realCandidate) == EOK;
}

bool NativeModuleLoader::ResolveLibrary(const char *fileName, char *resolvedPath, size_t resolvedSize) const
{
    if ((appCodePath_ == nullptr) || (fileName == nullptr)) {
        return false;
    }
    char candidate[PATH_MAX] = {0};
    if ((snprintf_s(candidate, sizeof(candidate), sizeof(candidate) - 1, "%s/%s", appCodePath_, fileName) > 0) &&
        ResolveCandidate(candidate, resolvedPath, resolvedSize)) {
        return true;
    }
    if ((snprintf_s(candidate, sizeof(candidate), sizeof(candidate) - 1, "%s/%s/%s", appCodePath_,
        SHARED_LIBS_PATH, fileName) > 0) && ResolveCandidate(candidate, resolvedPath, resolvedSize)) {
        return true;
    }
    DIR *directory = opendir(appCodePath_);
    if (directory == nullptr) {
        return false;
    }
    bool found = false;
    dirent *entry = nullptr;
    while ((entry = readdir(directory)) != nullptr) {
        if ((strcmp(entry->d_name, ".") == 0) || (strcmp(entry->d_name, "..") == 0)) {
            continue;
        }
        int result = snprintf_s(candidate, sizeof(candidate), sizeof(candidate) - 1, "%s/%s/%s/%s",
            appCodePath_, entry->d_name, SHARED_LIBS_PATH, fileName);
        if ((result > 0) && ResolveCandidate(candidate, resolvedPath, resolvedSize)) {
            found = true;
            break;
        }
    }
    closedir(directory);
    return found;
}

bool NativeModuleLoader::Load(const char *fileName, const char *moduleName)
{
    if ((fileName == nullptr) || (moduleName == nullptr)) {
        return false;
    }
    HandleNode *loadedNode = handles_;
    while (loadedNode != nullptr) {
        if ((loadedNode->module != nullptr) && (loadedNode->module->name != nullptr) &&
            (strcmp(loadedNode->module->name, moduleName) == 0)) {
            return true;
        }
        loadedNode = loadedNode->next;
    }
    char libraryPath[PATH_MAX] = {0};
    if (!ResolveLibrary(fileName, libraryPath, sizeof(libraryPath))) {
        return false;
    }
    const jsi_module *previousModule = JSIModuleRegistry::GetInstance()->Find(moduleName);
    void *handle = dlopen(libraryPath, RTLD_NOW | RTLD_LOCAL);
    if (handle == nullptr) {
        HILOG_ERROR(HILOG_MODULE_ACE, "NativeModuleLoader: dlopen failed: %{public}s", dlerror());
        return false;
    }
    const jsi_module *loadedModule = JSIModuleRegistry::GetInstance()->Find(moduleName);
    if ((loadedModule == nullptr) || (loadedModule == previousModule)) {
        dlclose(handle);
        return false;
    }
    HandleNode *node = new HandleNode();
    if (node == nullptr) {
        JSIModuleRegistry::GetInstance()->Unregister(loadedModule);
        dlclose(handle);
        return false;
    }
    node->handle = handle;
    node->module = loadedModule;
    node->next = handles_;
    handles_ = node;
    return true;
}

void NativeModuleLoader::UnloadAll()
{
    HandleNode *node = handles_;
    while (node != nullptr) {
        HandleNode *next = node->next;
        JSIModuleRegistry::GetInstance()->Unregister(node->module);
        dlclose(node->handle);
        delete node;
        node = next;
    }
    handles_ = nullptr;
}
} // namespace ACELite
} // namespace OHOS
