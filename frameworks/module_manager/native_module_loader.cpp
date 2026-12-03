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

#include <cerrno>
#include <cstdint>
#include <dlfcn.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "ace_log.h"
#include "ace_mem_base.h"
#include "internal/jsi_internal.h"
#include "jsi_module_registry.h"
#include "securec.h"

namespace OHOS {
namespace ACELite {
namespace {
constexpr char ASSET_JS_PATH[] = "/assets/js/";
constexpr char JSI_REGISTER_SYMBOL[] = "jsi_register_module_v1";
constexpr char NAPI_REGISTER_SYMBOL[] = "napi_register_module_v1";
constexpr const char *NATIVE_LIBRARY_SUFFIXES[] = {".z.so", ".so"};
#if defined(__linux__) && defined(LOCAL_NS_PREFERED)
constexpr char MODULE_NS[] = "moduleNs_";
#endif

// Directory names used by the Small installer for the current target ABI.
#if defined(__aarch64__)
constexpr const char *ABI_DIRS[] = {"aarch64-linux-ohos", "arm64-v8a"};
#elif defined(__arm__)
constexpr const char *ABI_DIRS[] = {"arm-linux-ohos", "armeabi-v7a"};
#elif defined(__riscv) && __riscv_xlen == 32
constexpr const char *ABI_DIRS[] = {"riscv32-linux-ohos", "riscv32"};
#elif defined(__riscv) && __riscv_xlen == 64
constexpr const char *ABI_DIRS[] = {"riscv64-linux-ohos", "riscv64"};
#elif defined(__x86_64__)
constexpr const char *ABI_DIRS[] = {"x86_64-linux-ohos", "x86_64"};
#else
constexpr const char *ABI_DIRS[] = {nullptr};
#endif

void *OpenPrivateLibrary(const char *path, const char *directory, const char *moduleRoot)
{
#if defined(__linux__) && defined(LOCAL_NS_PREFERED)
    // Use the <bundle>/<module> key from the installed module root.
    const char *moduleSeparator = strrchr(moduleRoot, '/');
    if (moduleSeparator == nullptr) {
        HILOG_ERROR(HILOG_MODULE_ACE, "Cannot find module separator in %{public}s", moduleRoot);
        return nullptr;
    }
    const char *bundleSeparator = static_cast<const char *>(memrchr(moduleRoot, '/', moduleSeparator - moduleRoot));
    const char *moduleKey = (bundleSeparator == nullptr ? moduleSeparator : bundleSeparator) + 1;
    char namespaceName[NS_NAME_MAX + 1] = {};
    if (strchr(moduleKey, '%') != nullptr ||
        snprintf_s(namespaceName, sizeof(namespaceName), NS_NAME_MAX, "%s%s", MODULE_NS, moduleKey) <= 0) {
        HILOG_ERROR(HILOG_MODULE_ACE, "Invalid native module namespace key %{public}s", moduleKey);
        return nullptr;
    }

    Dl_namespace appNamespace = {};
    dlns_init(&appNamespace, namespaceName);
    int result = dlns_create2(&appNamespace, directory, CREATE_INHERIT_DEFAULT | LOCAL_NS_PREFERED);
    if (result != 0 && result != EEXIST) {
        HILOG_ERROR(HILOG_MODULE_ACE, "Cannot configure native library directory %{public}s, error=%{public}d",
            directory, result);
        return nullptr;
    }
    void *handle = dlopen_ns(&appNamespace, path, RTLD_NOW | RTLD_LOCAL);
#else
    (void)directory;
    (void)moduleRoot;
    void *handle = dlopen(path, RTLD_NOW | RTLD_LOCAL);
#endif
    if (handle == nullptr) {
        HILOG_ERROR(HILOG_MODULE_ACE, "NativeModuleLoader: dlopen failed: %{public}s", dlerror());
    }
    return handle;
}
}

NativeModuleLoader* NativeModuleLoader::GetInstance()
{
    // Registered modules must remain available until the loader is destroyed.
    JSIModuleRegistry::GetInstance();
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

bool NativeModuleLoader::ResolveCandidate(const char *directory, const char *candidate,
    char *resolvedPath, size_t resolvedSize) const
{
    char realCandidate[PATH_MAX] = {0};
    if ((candidate == nullptr) || (realpath(candidate, realCandidate) == nullptr)) {
        return false;
    }
    size_t rootLength = strlen(directory);
    if ((strncmp(realCandidate, directory, rootLength) != 0) || (realCandidate[rootLength] != '/')) {
        return false;
    }
    struct stat fileStatus = {};
    if ((stat(realCandidate, &fileStatus) != 0) || !S_ISREG(fileStatus.st_mode)) {
        return false;
    }
    return strcpy_s(resolvedPath, resolvedSize, realCandidate) == EOK;
}

void *NativeModuleLoader::OpenLibrary(const char *moduleName) const
{
    if (appCodePath_ == nullptr) {
        HILOG_ERROR(HILOG_MODULE_ACE, "Cannot load %{public}s without a module root", moduleName);
        return nullptr;
    }
    for (const char *abi : ABI_DIRS) {
        char dir[PATH_MAX] = {};
        if (abi == nullptr) {
            HILOG_ERROR(HILOG_MODULE_ACE, "No native library ABI configured for %{public}s", moduleName);
            return nullptr;
        }
        if (snprintf_s(dir, sizeof(dir), sizeof(dir) - 1, "%s/libs/%s", appCodePath_, abi) <= 0) {
            HILOG_WARN(HILOG_MODULE_ACE, "Cannot format %{public}s library directory for ABI %{public}s",
                moduleName, abi);
            continue;
        }
        for (const char *suffix : NATIVE_LIBRARY_SUFFIXES) {
            char path[PATH_MAX] = {};
            if (snprintf_s(path, sizeof(path), sizeof(path) - 1, "%s/lib%s%s", dir, moduleName, suffix) <= 0) {
                HILOG_ERROR(HILOG_MODULE_ACE, "Cannot format library path for %{public}s in %{public}s",
                    moduleName, dir);
                return nullptr;
            }
            char resolved[PATH_MAX] = {};
            struct stat status = {};
            const int32_t statResult = lstat(path, &status);
            if (statResult != 0 && (errno == ENOENT || errno == ENOTDIR)) {
                continue;
            }
            if (statResult != 0) {
                HILOG_ERROR(HILOG_MODULE_ACE, "Cannot inspect native library %{public}s, errno=%{public}d",
                    path, errno);
                return nullptr;
            }
            if (!ResolveCandidate(dir, path, resolved, sizeof(resolved))) {
                HILOG_ERROR(HILOG_MODULE_ACE, "Invalid private library candidate %{public}s", path);
                return nullptr;
            }
            return OpenPrivateLibrary(resolved, dir, appCodePath_);
        }
    }
    HILOG_ERROR(HILOG_MODULE_ACE, "No native library for %{public}s under %{public}s/libs", moduleName, appCodePath_);
    return nullptr;
}

uint32_t NativeModuleLoader::InitFromHandle(const HandleNode &node, const char *name, JSIValue exports) const
{
    auto *registry = JSIModuleRegistry::GetInstance();
    const char *previousModuleName = registry->SetLoadingModuleName(node.moduleKey);
    const jsi_module *module = registry->Find(name);
    if (module == nullptr) {
        using RegisterModule = void (*)();
        auto registerModule = reinterpret_cast<RegisterModule>(dlsym(node.handle, JSI_REGISTER_SYMBOL));
        if (registerModule != nullptr) {
            registerModule();
            module = registry->Find(name);
        }
    }
    uint32_t code = 0;
    if (module == nullptr) {
        code = InitLiteModule(node.handle, name, exports);
    } else if (module->register_func == nullptr) {
        HILOG_ERROR(HILOG_MODULE_ACE, "Missing JSI registration callback for %{public}s", name);
        code = JSI_ERR_CODE_MODULE_SYMBOL_NOT_FOUND;
    } else {
        module->register_func(exports);
    }
    registry->SetLoadingModuleName(previousModuleName);
    return code;
}

// The Small compatibility entry uses JSI values and initializes exports in place.
uint32_t NativeModuleLoader::InitLiteModule(void *handle, const char *name, JSIValue exports) const
{
    using LiteEntry = JSIValue (*)(JSIValue, JSIValue);
    auto entry = reinterpret_cast<LiteEntry>(dlsym(handle, NAPI_REGISTER_SYMBOL));
    if (entry == nullptr) {
        HILOG_ERROR(HILOG_MODULE_ACE, "No JSI registration or Lite NAPI entry for %{public}s", name);
        return JSI_ERR_CODE_MODULE_SYMBOL_NOT_FOUND;
    }
    JSIValue env = JSI::CreateUndefined();
    JSIValue result = entry(env, exports);
    JSI::ReleaseValue(env);
    if (result == nullptr) {
        HILOG_ERROR(HILOG_MODULE_ACE, "Lite NAPI registration returned null for %{public}s", name);
        return JSI_ERR_CODE_MODULE_NOT_FOUND;
    }
#if (ENABLE_JERRY == 1)
    if (JSI::ValueIsError(result)) {
        ModuleInitErrorCapture::Record(AS_JERRY_VALUE(result));
        JSI::ReleaseValue(result);
        return JSI_ERR_CODE_MODULE_NOT_FOUND;
    }
#endif
    if (result != exports) {
        JSI::ReleaseValue(result);
    }
    return 0;
}

uint32_t NativeModuleLoader::Load(const char *moduleName, JSIValue exports)
{
    for (HandleNode *node = handles_; node != nullptr; node = node->next) {
        if (strcmp(node->moduleKey, moduleName) == 0) {
            return InitFromHandle(*node, moduleName, exports);
        }
    }
    // A constructor must register the module from this application library.
    auto *registry = JSIModuleRegistry::GetInstance();
    if (registry->Find(moduleName) != nullptr) {
        return JSI_ERR_CODE_MODULE_SYMBOL_NOT_FOUND;
    }
    HandleNode *node = new HandleNode();
    if (node == nullptr) {
        HILOG_ERROR(HILOG_MODULE_ACE, "Cannot allocate native library handle node for %{public}s", moduleName);
        return JSI_ERR_CODE_MODULE_NOT_FOUND;
    }
    node->moduleKey = strdup(moduleName);
    if (node->moduleKey == nullptr) {
        HILOG_ERROR(HILOG_MODULE_ACE, "Cannot copy native module name %{public}s", moduleName);
        delete node;
        return JSI_ERR_CODE_MODULE_NOT_FOUND;
    }
    const char *previousModuleName = registry->SetLoadingModuleName(node->moduleKey);
    node->handle = OpenLibrary(moduleName);
    registry->SetLoadingModuleName(previousModuleName);
    if (node->handle == nullptr) {
        UnloadModule(node);
        return JSI_ERR_CODE_MODULE_DLOPEN_FAILED;
    }
    for (HandleNode *loaded = handles_; loaded != nullptr; loaded = loaded->next) {
        if (loaded->handle == node->handle) {
            UnloadModule(node);
            return InitFromHandle(*loaded, moduleName, exports);
        }
    }
    uint32_t code = InitFromHandle(*node, moduleName, exports);
    if (code != 0) {
        UnloadModule(node);
        return code;
    }
    node->next = handles_;
    handles_ = node;
    return 0;
}

void NativeModuleLoader::UnloadModule(HandleNode *node) const
{
    JSIModuleRegistry::GetInstance()->UnregisterByModuleKey(node->moduleKey);
    if (node->handle != nullptr) {
        dlclose(node->handle);
    }
    free(node->moduleKey);
    delete node;
}

void NativeModuleLoader::UnloadAll()
{
    HandleNode *node = handles_;
    while (node != nullptr) {
        HandleNode *next = node->next;
        UnloadModule(node);
        node = next;
    }
    handles_ = nullptr;
}
} // namespace ACELite
} // namespace OHOS
