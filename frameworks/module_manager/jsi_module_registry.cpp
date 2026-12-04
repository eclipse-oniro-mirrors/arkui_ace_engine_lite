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

#include "jsi_module_registry.h"
#include <cstring>
#include "ace_log.h"
#include "ace_mem_base.h"

namespace OHOS {
namespace ACELite {

JSIModuleRegistry* JSIModuleRegistry::GetInstance()
{
    static JSIModuleRegistry instance;
    return &instance;
}

void JSIModuleRegistry::Register(const jsi_module* mod)
{
    if ((mod == nullptr) || (mod->name == nullptr) || (mod->register_func == nullptr)) {
        HILOG_ERROR(HILOG_MODULE_ACE, "JSIModuleRegistry: invalid module descriptor");
        return;
    }

    ModuleNode* current = head_;
    while (current != nullptr) {
        if ((current->module != nullptr) && (current->module->name != nullptr) &&
            (std::strcmp(current->module->name, mod->name) == 0)) {
            HILOG_WARN(HILOG_MODULE_ACE, "JSIModuleRegistry: module %{public}s already registered", mod->name);
            return;
        }
        current = current->next;
    }

    ModuleNode* node = new ModuleNode();
    if (node == nullptr) {
        HILOG_ERROR(HILOG_MODULE_ACE, "JSIModuleRegistry: allocate module node failed");
        return;
    }
    node->module = mod;
    node->moduleKey = loadingModuleName_;
    node->next = head_;
    head_ = node;

    HILOG_DEBUG(HILOG_MODULE_ACE, "JSIModuleRegistry: registered module %{public}s", mod->name);
}

const jsi_module* JSIModuleRegistry::Find(const char* name) const
{
    if (name == nullptr) {
        return nullptr;
    }
    ModuleNode* current = head_;
    while (current != nullptr) {
        if ((current->module != nullptr) && (current->module->name != nullptr) &&
            (std::strcmp(current->module->name, name) == 0)) {
            return current->module;
        }
        current = current->next;
    }
    return nullptr;
}

bool JSIModuleRegistry::Unregister(const jsi_module* mod)
{
    if (mod == nullptr) {
        return false;
    }
    ModuleNode* previous = nullptr;
    ModuleNode* current = head_;
    while (current != nullptr) {
        if (current->module == mod) {
            if (previous == nullptr) {
                head_ = current->next;
            } else {
                previous->next = current->next;
            }
            delete current;
            return true;
        }
        previous = current;
        current = current->next;
    }
    return false;
}

const char* JSIModuleRegistry::SetLoadingModuleName(const char* moduleName)
{
    const char* previousModuleName = loadingModuleName_;
    loadingModuleName_ = moduleName;
    return previousModuleName;
}

void JSIModuleRegistry::UnregisterByModuleKey(const char* moduleKey)
{
    if (moduleKey == nullptr) {
        return;
    }
    ModuleNode** link = &head_;
    while (*link != nullptr) {
        ModuleNode* node = *link;
        if (node->moduleKey != nullptr && std::strcmp(node->moduleKey, moduleKey) == 0) {
            *link = node->next;
            delete node;
        } else {
            link = &node->next;
        }
    }
}

} // namespace ACELite
} // namespace OHOS

extern "C" void jsi_module_register(jsi_module* mod)
{
    OHOS::ACELite::JSIModuleRegistry::GetInstance()->Register(mod);
}

extern "C" void jsi_define_properties(OHOS::ACELite::JSIValue exports,
    const jsi_property_descriptor* descs, size_t count)
{
    if ((exports == 0) || (descs == nullptr) || (count == 0)) {
        return;
    }
    for (size_t i = 0; i < count; i++) {
        const jsi_property_descriptor* desc = &descs[i];
        if (desc->name == nullptr) {
            continue;
        }
        if (desc->method != nullptr) {
            OHOS::ACELite::JSIValue fn = OHOS::ACELite::JSI::CreateFunction(desc->method);
            OHOS::ACELite::JSI::SetNamedProperty(exports, desc->name, fn);
            OHOS::ACELite::JSI::ReleaseValue(fn);
        } else if ((desc->getter != nullptr) || (desc->setter != nullptr)) {
            OHOS::ACELite::JSI::DefineNamedProperty(exports, desc->name, desc->setter, desc->getter);
        } else if (desc->value != 0) {
            OHOS::ACELite::JSI::SetNamedProperty(exports, desc->name, desc->value);
        }
    }
}
