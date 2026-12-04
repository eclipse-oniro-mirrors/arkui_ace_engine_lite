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

#include "native_module_static_loader.h"
#include <cstdint>
#include <cstring>
#include "ace_log.h"

namespace OHOS {
namespace ACELite {
bool NativeModuleStaticLoader::LoadModule(const char *name, JSIValue exports) const
{
    if ((name == nullptr) || (exports == 0)) {
        HILOG_ERROR(HILOG_MODULE_ACE, "Invalid name or exports for static native module");
        return false;
    }
#if defined(__GNUC__) || defined(__clang__)
    // the boundary symbols are weak: they are null on targets whose linker
    // script does not define the .napi_module section
    const auto start = reinterpret_cast<std::uintptr_t>(&START_NAPI_MODULE);
    const auto stop = reinterpret_cast<std::uintptr_t>(&STOP_NAPI_MODULE);
    if ((start == 0) || (stop <= start)) {
        HILOG_ERROR(HILOG_MODULE_ACE, "No .napi_module section available for %{public}s", name);
        return false;
    }
    if (start % alignof(NativeModule) != 0) {
        HILOG_ERROR(HILOG_MODULE_ACE, "Misaligned .napi_module section for %{public}s", name);
        return false;
    }
    for (auto address = start; stop - address >= sizeof(NativeModule); address += sizeof(NativeModule)) {
        const auto *current = reinterpret_cast<const NativeModule *>(address);
        if ((current->name == nullptr) || (std::strcmp(current->name, name) != 0)) {
            continue;
        }
        if (current->registerFunc == nullptr) {
            HILOG_WARN(HILOG_MODULE_ACE, "Skipping empty static registration for %{public}s", name);
            continue;
        }
        JSIValue env = JSI::CreateUndefined();
        JSIValue result = current->registerFunc(env, exports);
        JSI::ReleaseValue(env);
        if (result == nullptr) {
            HILOG_ERROR(HILOG_MODULE_ACE, "Static registration returned null for %{public}s", name);
            return false;
        }
        if (result != exports) {
            JSI::ReleaseValue(result);
        }
        HILOG_INFO(HILOG_MODULE_ACE, "NativeModuleStaticLoader: loaded module %{public}s", name);
        return true;
    }
    HILOG_ERROR(HILOG_MODULE_ACE, "No usable static registration for %{public}s", name);
#else
    HILOG_ERROR(HILOG_MODULE_ACE, "Static native module lookup is unavailable for %{public}s", name);
#endif
    return false;
}
} // namespace ACELite
} // namespace OHOS
