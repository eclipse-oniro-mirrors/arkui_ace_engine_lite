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

#ifndef OHOS_ACELITE_JSI_MODULE_REGISTRY_H
#define OHOS_ACELITE_JSI_MODULE_REGISTRY_H

#include "jsi_types.h"
#include "jsi_module.h"
#include "memory_heap.h"

namespace OHOS {
namespace ACELite {

/**
 * @brief Singleton registry for JSI modules.
 *
 * Maintains a linked list of jsi_module entries registered via
 * jsi_module_register() (typically called from __attribute__((constructor))
 * via the JSI_MODULE macro, or from the jsi_register_module_v1 export
 * symbol during dlopen).
 *
 * The ModuleManager queries this registry for statically registered modules
 * and modules registered when an application library is loaded.
 * Registration and lookup run on the ACE engine thread. This class does not
 * provide synchronization for concurrent callers.
 *
 * @since 6.0
 */
class JSIModuleRegistry : public MemoryHeap {
public:
    /**
     * @brief Get the singleton instance.
     */
    static JSIModuleRegistry* GetInstance();

    /**
     * @brief Register a JSI module to the registry.
     *
     * Adds the module to the head of the linked list. If a module with
     * the same name already exists, it is not added again (dedup).
     *
     * @param mod Pointer to the jsi_module (must remain valid for the
     *            module's lifetime; typically a static variable).
     */
    void Register(const jsi_module* mod);

    /**
     * @brief Find a registered JSI module by name.
     *
     * @param name Module name to search for (e.g. "entry").
     * @return Pointer to the jsi_module if found, nullptr otherwise.
     */
    const jsi_module* Find(const char* name) const;

    /**
     * @brief Remove one module registration before its library is unloaded.
     *
     * @param mod Module descriptor previously passed to Register.
     * @return true when the descriptor was registered and removed.
     */
    bool Unregister(const jsi_module* mod);

    /**
     * @brief Set the key associated with new registrations during library loading.
     *
     * @param moduleName Module key, or nullptr to clear it. The loader retains
     *                   the key until its registrations are removed.
     * @return Previous module key, or nullptr if no key was set.
     */
    const char* SetLoadingModuleName(const char* moduleName);

    /**
     * @brief Remove all registrations for a module key before unloading its library.
     *
     * @param moduleKey Key used during loading. If nullptr, the call returns immediately.
     */
    void UnregisterByModuleKey(const char* moduleKey);

private:
    struct ModuleNode : public MemoryHeap {
        const jsi_module* module;
        const char* moduleKey;
        ModuleNode* next;
    };

    ModuleNode* head_ = nullptr;
    const char* loadingModuleName_ = nullptr;
};

} // namespace ACELite
} // namespace OHOS

#endif // OHOS_ACELITE_JSI_MODULE_REGISTRY_H
