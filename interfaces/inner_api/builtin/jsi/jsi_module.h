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

#ifndef OHOS_ACELITE_JSI_MODULE_H
#define OHOS_ACELITE_JSI_MODULE_H

#include <stddef.h>

#include "jsi_types.h"
#include "jsi.h"

typedef void (*jsi_register_func)(OHOS::ACELite::JSIValue exports);

typedef struct jsi_module {
    int version;
    const char *name;
    jsi_register_func register_func;
} jsi_module;

typedef struct jsi_property_descriptor {
    const char *name;
    OHOS::ACELite::JSIValue name_symbol;
    OHOS::ACELite::JSIFunctionHandler method;
    OHOS::ACELite::JSIFunctionHandler getter;
    OHOS::ACELite::JSIFunctionHandler setter;
    OHOS::ACELite::JSIValue value;
    int attributes;
} jsi_property_descriptor;

#define JSI_PROP_DEFAULT      0
#define JSI_PROP_WRITABLE     (1 << 0)
#define JSI_PROP_ENUMERABLE   (1 << 1)
#define JSI_PROP_CONFIGURABLE (1 << 2)
#define JSI_PROP_DEFAULT_METHOD (JSI_PROP_WRITABLE | JSI_PROP_ENUMERABLE | JSI_PROP_CONFIGURABLE)

#define DECLARE_JSI_FUNCTION(name, func) \
    { (name), 0, (func), nullptr, nullptr, 0, JSI_PROP_DEFAULT_METHOD }

extern "C" {
void jsi_module_register(jsi_module *mod);
void jsi_define_properties(OHOS::ACELite::JSIValue exports,
                           const jsi_property_descriptor *descs, size_t count);
}

#define JSI_MODULE(modname, regfunc)                                       \
    static void regfunc(OHOS::ACELite::JSIValue exports);                  \
    static jsi_module _jsi_module_##modname = { 1, #modname, regfunc };    \
    __attribute__((constructor)) static void _jsi_register_##modname(void) \
    {                                                                      \
        jsi_module_register(&_jsi_module_##modname);                       \
    }                                                                      \
    static void regfunc(OHOS::ACELite::JSIValue exports)

#endif // OHOS_ACELITE_JSI_MODULE_H
