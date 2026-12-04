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

#ifndef OHOS_ACELITE_NATIVE_MODULE_LOADER_H
#define OHOS_ACELITE_NATIVE_MODULE_LOADER_H

#include "jsi_module.h"
#include "memory_heap.h"
#include "non_copyable.h"

namespace OHOS {
namespace ACELite {
class NativeModuleLoader final : public MemoryHeap {
public:
    ACE_DISALLOW_COPY_AND_MOVE(NativeModuleLoader);

    static NativeModuleLoader* GetInstance();
    void SetAppCodePath(const char *abilityPath);
    uint32_t Load(const char *moduleName, JSIValue exports);
    void UnloadAll();

private:
    struct HandleNode : public MemoryHeap {
        void *handle = nullptr;
        char *moduleKey = nullptr;
        HandleNode *next = nullptr;
    };

    NativeModuleLoader() = default;
    ~NativeModuleLoader();
    void *OpenLibrary(const char *moduleName) const;
    uint32_t InitFromHandle(const HandleNode &node, const char *moduleName, JSIValue exports) const;
    uint32_t InitLiteModule(void *handle, const char *name, JSIValue exports) const;
    void UnloadModule(HandleNode *node) const;
    bool ResolveCandidate(const char *directory, const char *candidate, char *resolvedPath, size_t resolvedSize) const;

    char *appCodePath_ = nullptr;
    HandleNode *handles_ = nullptr;
};
} // namespace ACELite
} // namespace OHOS

#endif // OHOS_ACELITE_NATIVE_MODULE_LOADER_H
