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

#include "xcomponent_component.h"

#if (FEATURE_COMPONENT_XCOMPONENT == 1)

#include "async_task_manager.h"
#include "component_utils.h"
#include "gfx_utils/graphic_log.h"
#include "js_fwk_common.h"
#include "securec.h"

#include <cstdio>
#include <cstring>

namespace {
void InvalidateTask(void *data)
{
    OHOS::UIXComponentView *view = static_cast<OHOS::UIXComponentView *>(data);
    if (view != nullptr) {
        view->InvalidateRect(view->GetRect(), view);
    }
}
} // namespace

namespace OHOS {
namespace ACELite {

namespace {
constexpr uint8_t SURFACE_ID_BUF_LEN = 24;
} // namespace

const char * const XComponentComponent::FUNC_GET_SURFACE_ID = "getXComponentSurfaceId";

XComponentComponent::XComponentComponent(jerry_value_t options, jerry_value_t children,
                                         AppStyleManager *styleManager)
    : Component(options, children, styleManager)
{
    SetComponentName(K_XCOMPONENT);
    RegisterNamedFunction(FUNC_GET_SURFACE_ID, GetXComponentSurfaceId);
    if (jerry_value_is_array(children) && (jerry_get_array_length(children) > 0)) {
        GRAPHIC_LOGW("XComponentComponent: children are not supported, ignored");
    }
}

XComponentComponent::~XComponentComponent()
{
    ReleaseJSValues();
}

bool XComponentComponent::CreateNativeViews()
{
    surfaceView_ = std::make_unique<UIXComponentView>();
    if (!surfaceView_->IsReady()) {
        GRAPHIC_LOGE("XComponentComponent: create native view failed");
        return false;
    }
    surfaceView_->RegisterFrameAvailableCallback(OnFrameAvailable, this);
    return true;
}

void XComponentComponent::ReleaseNativeViews()
{
    if (surfaceView_ != nullptr) {
        surfaceView_->FireDestroy();
    }
    ReleaseJSValues();
    ready_ = false;
    surfaceId_ = 0;
    if (surfaceView_ != nullptr) {
        AsyncTaskManager::GetInstance().CancelWithContext(surfaceView_.get());
    }
    surfaceView_.reset();
}

UIView *XComponentComponent::GetComponentRootView() const
{
    return surfaceView_.get();
}

bool XComponentComponent::SetPrivateAttribute(uint16_t attrKeyId, jerry_value_t attrValue)
{
    if (attrKeyId == K_TYPE) {
        if (!jerry_value_is_string(attrValue)) {
            return false;
        }
        constexpr size_t TYPE_BUF_LEN = 16;
        char typeBuf[TYPE_BUF_LEN] = { 0 };
        jerry_size_t len = jerry_string_to_char_buffer(attrValue,
            reinterpret_cast<jerry_char_t *>(typeBuf), TYPE_BUF_LEN - 1);
        if ((len != strlen("surface")) || (strcmp(typeBuf, "surface") != 0)) {
            GRAPHIC_LOGE("XComponentComponent: only support type surface");
            return false;
        }
        return true;
    }
    return Component::SetPrivateAttribute(attrKeyId, attrValue);
}

bool XComponentComponent::RegisterPrivateEventListener(uint16_t eventTypeId, jerry_value_t funcValue,
                                                       bool isStopPropagation)
{
    if (eventTypeId == K_LOAD) {
        if (onLoadFunc_ != UNDEFINED) {
            jerry_release_value(onLoadFunc_);
        }
        onLoadFunc_ = jerry_acquire_value(funcValue);
        if (surfaceView_ != nullptr) {
            surfaceView_->RegisterLoadCallback(OnLoadEvent, this);
        }
        return true;
    }
    if (eventTypeId == K_DESTROY) {
        if (onDestroyFunc_ != UNDEFINED) {
            jerry_release_value(onDestroyFunc_);
        }
        onDestroyFunc_ = jerry_acquire_value(funcValue);
        if (surfaceView_ != nullptr) {
            surfaceView_->RegisterDestroyCallback(OnDestroyEvent, this);
        }
        return true;
    }
    return Component::RegisterPrivateEventListener(eventTypeId, funcValue, isStopPropagation);
}

void XComponentComponent::PostRender()
{
    if (ready_) {
        return;
    }
    if (surfaceId_ == 0 && surfaceView_ != nullptr) {
        surfaceId_ = surfaceView_->GetSurfaceId();
    }
    ready_ = (surfaceId_ != 0);
    if (ready_ && surfaceView_ != nullptr) {
        // onload fires synchronously once after the first layout; keeping it
        // here preserves the "onload before onShow" order the JS XTS relies
        // on. If a re-entrancy issue is ever confirmed, move FireLoad to the
        // next UI task and re-run the XTS onload/onShow checks.
        surfaceView_->FireLoad();
    }
}

void XComponentComponent::OnFrameAvailable(void *data)
{
    XComponentComponent *component = static_cast<XComponentComponent *>(data);
    if ((component == nullptr) || (component->surfaceView_ == nullptr)) {
        return;
    }
    AsyncTaskManager::GetInstance().Dispatch(InvalidateTask, component->surfaceView_.get(),
                                             component->surfaceView_.get());
}

void XComponentComponent::OnLoadEvent(void *data)
{
    XComponentComponent *component = static_cast<XComponentComponent *>(data);
    if (component != nullptr && jerry_value_is_function(component->onLoadFunc_)) {
        CallJSFunctionAutoRelease(component->onLoadFunc_, UNDEFINED, nullptr, 0);
    }
}

void XComponentComponent::OnDestroyEvent(void *data)
{
    XComponentComponent *component = static_cast<XComponentComponent *>(data);
    if (component != nullptr && jerry_value_is_function(component->onDestroyFunc_)) {
        CallJSFunctionAutoRelease(component->onDestroyFunc_, UNDEFINED, nullptr, 0);
    }
}

void XComponentComponent::ReleaseJSValues()
{
    if (onLoadFunc_ != UNDEFINED) {
        jerry_release_value(onLoadFunc_);
        onLoadFunc_ = UNDEFINED;
    }
    if (onDestroyFunc_ != UNDEFINED) {
        jerry_release_value(onDestroyFunc_);
        onDestroyFunc_ = UNDEFINED;
    }
}

JSValue XComponentComponent::GetXComponentSurfaceId(const jerry_value_t func, const jerry_value_t context,
                                                    const jerry_value_t args[], const jerry_length_t argsNum)
{
    (void)func;
    (void)args;
    (void)argsNum;
    XComponentComponent *component = static_cast<XComponentComponent *>(
        ComponentUtils::GetComponentFromBindingObject(context));
    if (component == nullptr || !component->IsReady()) {
        return jerry_create_string(reinterpret_cast<const jerry_char_t *>(""));
    }
    char idBuf[SURFACE_ID_BUF_LEN] = { 0 };
    int32_t ret = snprintf_s(idBuf, sizeof(idBuf), sizeof(idBuf) - 1, "%llu",
                         static_cast<unsigned long long>(component->surfaceId_));
    if (ret <= 0) {
        return jerry_create_string(reinterpret_cast<const jerry_char_t *>(""));
    }
    return jerry_create_string(reinterpret_cast<const jerry_char_t *>(idBuf));
}

} // namespace ACELite
} // namespace OHOS

#endif // FEATURE_COMPONENT_XCOMPONENT
