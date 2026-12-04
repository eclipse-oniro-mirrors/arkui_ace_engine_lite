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

#ifndef OHOS_ACELITE_NATIVE_MODULE_STATIC_LOADER_H
#define OHOS_ACELITE_NATIVE_MODULE_STATIC_LOADER_H

#include <cstdint>
#include "jsi.h"
#include "memory_heap.h"
#include "non_copyable.h"

namespace OHOS {
namespace ACELite {
/**
 * @brief Entry function of a napi compatible native module.
 *
 * Lite system equivalent of napi_register_module_v1. L0/L1 has no standalone
 * napi_env, so env is an undefined JSIValue and modules are expected to fill
 * the exports object passed in; the returned value is released by the loader
 * when it differs from exports.
 */
typedef JSIValue (*NativeModuleEntry)(JSIValue env, JSIValue exports);

/**
 * @brief Descriptor of a napi compatible module statically linked into the
 *        firmware through the .napi_module linker section.
 */
struct NativeModule {
    int32_t version;                     /* registration version */
    const char *name;                /* module name */
    NativeModuleEntry registerFunc;  /* entry filling the exports object */
};

// The linker provides the .napi_module boundaries. Weak references allow targets without this section.
#if defined(__GNUC__) || defined(__clang__)
extern "C" {
extern const char START_NAPI_MODULE __asm__("__start_napi_module") __attribute__((weak));
extern const char STOP_NAPI_MODULE __asm__("__stop_napi_module") __attribute__((weak));
}
#endif

/**
 * @brief Loader for napi compatible modules statically linked into the
 *        firmware (mini system).
 *
 * Walks the .napi_module linker section to find the module with the given
 * name and initializes it onto the exports object. JSI modules registered
 * through the JSI_MODULE/JSI_MODULE_STATIC macros are NOT handled here,
 * they are resolved by JSIModuleRegistry instead.
 */
class NativeModuleStaticLoader final : public MemoryHeap {
public:
    ACE_DISALLOW_COPY_AND_MOVE(NativeModuleStaticLoader);
    /**
     * @brief Get the single instance of NativeModuleStaticLoader
     *
     * @returns the instance
     */
    static NativeModuleStaticLoader* GetInstance()
    {
        static NativeModuleStaticLoader instance;
        return &instance;
    }

    /**
     * @brief Load a statically registered napi compatible module.
     *
     * @param name module name, e.g. "sensor" of libohos_sensor.z.so
     * @param exports pre-created exports object filled by the module entry
     * @return true when the module is found and registerFunc returns a non-null value
     */
    bool LoadModule(const char *name, JSIValue exports) const;

private:
    NativeModuleStaticLoader() {}
    ~NativeModuleStaticLoader() {}
};
} // namespace ACELite
} // namespace OHOS

#endif // OHOS_ACELITE_NATIVE_MODULE_STATIC_LOADER_H
