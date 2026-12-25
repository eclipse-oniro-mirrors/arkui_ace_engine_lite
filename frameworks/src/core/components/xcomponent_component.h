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

#ifndef OHOS_ACELITE_XCOMPONENT_COMPONENT_H
#define OHOS_ACELITE_XCOMPONENT_COMPONENT_H

#include "acelite_config.h"

#if (FEATURE_COMPONENT_XCOMPONENT == 1)

#include "component.h"
#include "ui_xcomponent_view.h"

#include <memory>

namespace OHOS {
namespace ACELite {

class XComponentComponent final : public Component {
public:
    XComponentComponent() = delete;
    XComponentComponent(const XComponentComponent &) = delete;
    XComponentComponent &operator=(const XComponentComponent &) = delete;

    XComponentComponent(jerry_value_t options, jerry_value_t children, AppStyleManager *styleManager);
    ~XComponentComponent() override;

protected:
    bool CreateNativeViews() override;
    void ReleaseNativeViews() override;
    UIView *GetComponentRootView() const override;
    bool SetPrivateAttribute(uint16_t attrKeyId, jerry_value_t attrValue) override;
    bool RegisterPrivateEventListener(uint16_t eventTypeId, jerry_value_t funcValue,
                                     bool isStopPropagation) override;
    void PostRender() override;

private:
    static void OnLoadEvent(void *data);
    static void OnDestroyEvent(void *data);
    static void OnFrameAvailable(void *data);

    void ReleaseJSValues();
    bool IsReady() const
    {
        return surfaceId_ != 0;
    }

    static JSValue GetXComponentSurfaceId(const jerry_value_t func, const jerry_value_t context,
                                          const jerry_value_t args[], const jerry_length_t argsNum);

    static const char * const FUNC_GET_SURFACE_ID;

    std::unique_ptr<UIXComponentView> surfaceView_;
    uint64_t surfaceId_ { 0 };
    bool ready_ { false };
    jerry_value_t onLoadFunc_ { UNDEFINED };
    jerry_value_t onDestroyFunc_ { UNDEFINED };
};

} // namespace ACELite
} // namespace OHOS

#endif // FEATURE_COMPONENT_XCOMPONENT

#endif // OHOS_ACELITE_XCOMPONENT_COMPONENT_H
