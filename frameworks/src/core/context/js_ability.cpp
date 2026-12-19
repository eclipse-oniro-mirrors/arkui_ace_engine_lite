/*
 * Copyright (c) 2020-2021 Huawei Device Co., Ltd.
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

#include "js_ability.h"

#include <cstring>
#include "ace_event_error_code.h"
#include "ace_log.h"
#include "acelite_config.h"
#include "async_task_manager.h"
#if (OHOS_ACELITE_PRODUCT_WATCH == 1)
#include "dft_impl.h"
#endif // OHOS_ACELITE_PRODUCT_WATCH
#include "fatal_handler.h"
#include "js_ability_impl.h"
#include "js_async_work.h"
#include "js_profiler.h"
#ifdef ENABLE_PRELOAD_APP // app preload
#include "preload_seam.h"
#endif
#include "product_adapter.h"
#if (defined(__LINUX__) || defined(__LITEOS_A__))
#include "ace_ability.h"
#endif
#include "module_manager.h"

namespace OHOS {
namespace ACELite {
/**
 * This is a helper function to cast void* to JSAbilityImpl*, for header separating purpose.
 */
static JSAbilityImpl *CastAbilityImpl(void *abilityImpl)
{
    if (abilityImpl == nullptr) {
        return nullptr;
    }

    return static_cast<JSAbilityImpl *>(abilityImpl);
}

static void DumpNativeMemoryUsage()
{
#if (OHOS_ACELITE_PRODUCT_WATCH == 1)
    NativeMemInfo memInfo;
    ProductAdapter::GetNativeMemInfo(&memInfo);
    HILOG_DEBUG(HILOG_MODULE_ACE, "available free size: %{public}d", memInfo.freeSize);
#endif // OHOS_ACELITE_PRODUCT_WATCH
}

/**
 * Entry guards of Launch: not-yet-launched instance plus non-empty path and
 * bundle name. Logs verbatim (WARN for re-entry, ERROR with the upstream
 * error codes for invalid inputs) and keeps the upstream check order.
 */
static bool CanLaunch(void *abilityImpl, const char * const abilityPath, const char * const bundleName)
{
    if (abilityImpl != nullptr) {
        HILOG_WARN(HILOG_MODULE_ACE, "Launch only can be triggered once");
        return false;
    }
    if ((abilityPath == nullptr) || (strlen(abilityPath) == 0)) {
        HILOG_ERROR(HILOG_MODULE_ACE, "invalid app path");
        ACE_ERROR_CODE_PRINT(EXCE_ACE_FWK_LAUNCH_FAILED, EXCE_ACE_INVALID_APP_PATH);
        return false;
    }
    if ((bundleName == nullptr) || (strlen(bundleName) == 0)) {
        HILOG_ERROR(HILOG_MODULE_ACE, "invalid bundle name");
        ACE_ERROR_CODE_PRINT(EXCE_ACE_FWK_LAUNCH_FAILED, EXCE_ACE_INVALID_BUNDLE_NAME);
        return false;
    }
    return true;
}

/**
 * Wires the async work plumbing and the module manager before the ability
 * impl is created (upstream sequence, moved verbatim from Launch).
 */
static void PrepareLaunchRuntime()
{
#if (MOCK_JS_ASYNC_WORK != 1)
    JsAsyncWork::SetFatalHandleFunc(FatalHandler::IsErrorHittedWrapper, FatalHandler::IsAppExitingWrapper);
#endif
#if (defined(__LINUX__) || defined(__LITEOS_A__))
    JsAsyncWork::SetPostUITaskFunc(AceAbility::PostUITask);
#endif
    ModuleManager::GetInstance()->SetBundleNameGetter(JSAbility::GetPackageName);
    DumpNativeMemoryUsage();
}

/**
 * Delivers the Create lifecycle call for the just-initialized impl (the
 * multi-task variant carries no page routing info).
 */
static void DeliverLaunchCreate(JSAbilityImpl *jsAbilityImpl, const char * const pageInfo)
{
#ifdef _MINI_MULTI_TASKS_
    jsAbilityImpl->DeliverCreate();
#else
    jsAbilityImpl->DeliverCreate(pageInfo);
#endif
}

#ifdef ENABLE_PRELOAD_APP // app preload

// preload seam — a normal launch takes the render tick
// over before InitEnvironment (upstream sequence); a preload launch yields
// it until the suspended task is resumed.
static void TakeOverRenderTickOnNormalLaunch(bool isPreload)
{
    if (!isPreload) {
        ProductAdapter::UpdateRenderTickAcceptable(true);
    }
}

// same contract as TakeOverRenderTickOnNormalLaunch, for
// the async work environment status (skipped on simulator builds).
static void TakeOverAsyncEnvOnNormalLaunch(bool isPreload)
{
#if (MOCK_JS_ASYNC_WORK != 1)
    if (!isPreload) {
        JsAsyncWork::SetEnvStatus(true);
    }
#endif
}

// after InitEnvironment the suspended preload task has
// been resumed by the ability manager — take the render tick and the async
// env over now. Returns true for a preload launch so the caller marks the
// ability active (the first render tick is processed).
static bool TakeOverResourcesOnPreloadResume(bool isPreload)
{
    if (isPreload) {
        ProductAdapter::UpdateRenderTickAcceptable(true);
#if (MOCK_JS_ASYNC_WORK != 1)
        JsAsyncWork::SetEnvStatus(true);
#endif
        return true;
    }
    return false;
}
#endif // ENABLE_PRELOAD_APP

JSAbility::~JSAbility()
{
    // check the status
    if (jsAbilityImpl_ != nullptr) {
        // the JSAbility instance can only be destroied after transfering the app to DESTROY state
        ProductAdapter::RestoreSystemWrapper("AMS is deleting app task but without normal lifecycle transition!");
    }
}

void JSAbility::Launch(const char * const abilityPath, const char * const bundleName, uint16_t token,
                       const char *pageInfo)
{
    if (!CanLaunch(jsAbilityImpl_, abilityPath, bundleName)) {
        return;
    }

    HILOG_INFO(HILOG_MODULE_ACE, "LIFECYCLE: JS Ability is launching");
#ifdef ENABLE_PRELOAD_APP // app preload
    // preload seam — one decision for the whole launch group: a preload launch
    // yields the render tick/async env until resume (also resets the exiting flag)
    const bool isPreload = PreloadSeam::Get()->OnLaunchBegin(abilityPath, bundleName, token);
#endif

    PrepareLaunchRuntime();
    jsAbilityImpl_ = new JSAbilityImpl();
    if (jsAbilityImpl_ == nullptr) {
        HILOG_ERROR(HILOG_MODULE_ACE, "Create JSAbilityRuntime failed");
        return;
    }
    START_TRACING(LAUNCH);
    // mark the flag in advance to make sure we can take over render tick as soon as possible
#ifdef ENABLE_PRELOAD_APP // app preload
    TakeOverRenderTickOnNormalLaunch(isPreload);
#else
    ProductAdapter::UpdateRenderTickAcceptable(true);
#endif
    JSAbilityImpl *jsAbilityImpl = CastAbilityImpl(jsAbilityImpl_);
#ifdef ENABLE_PRELOAD_APP // app preload
    TakeOverAsyncEnvOnNormalLaunch(isPreload);
#else
#if (MOCK_JS_ASYNC_WORK != 1)
    // simulator uses the self-implementation for async work, this interface is not included
    JsAsyncWork::SetEnvStatus(true);
#endif
#endif
    jsAbilityImpl->InitEnvironment(abilityPath, bundleName, token);
#ifdef ENABLE_PRELOAD_APP // app preload
    if (TakeOverResourcesOnPreloadResume(isPreload)) {
        // mark the ability active so the first render tick is processed
        isActived_ = true;
    }
#endif
    ACE_EVENT_PRINT(MT_ACE_FWK_LAUNCHING, 0);
    FatalHandler::GetInstance().RegisterFatalHandler(this);
    DeliverLaunchCreate(jsAbilityImpl, pageInfo);
    ProductAdapter::UpdateDefaultFont();
    STOP_TRACING();
    OUTPUT_TRACE();
}

#ifdef _MINI_MULTI_TASKS_
void JSAbility::OnRestoreData(AbilitySlite::AbilitySavedData *data)
{
    if (jsAbilityImpl_ == nullptr) {
        HILOG_ERROR(HILOG_MODULE_ACE, "Must trigger Launch first");
        return;
    }
    JSAbilityImpl *jsAbilityImpl = CastAbilityImpl(jsAbilityImpl_);
    jsAbilityImpl->OnRestoreData(data);
}
#endif

void JSAbility::Show()
{
    if (jsAbilityImpl_ == nullptr) {
        HILOG_ERROR(HILOG_MODULE_ACE, "Must trigger Launch first");
        return;
    }

    HILOG_INFO(HILOG_MODULE_ACE, "LIFECYCLE: JS Ability will be shown");
    ACE_EVENT_PRINT(MT_ACE_FWK_ACTIVING, 0);
    FatalHandler::GetInstance().SetExitingFlag(false);
    JSAbilityImpl *jsAbilityImpl = CastAbilityImpl(jsAbilityImpl_);
    jsAbilityImpl->Show();
    AsyncTaskManager::GetInstance().SetFront(true);
    ProductAdapter::UpdateRenderTickAcceptable(true);
    isActived_ = true;
}

void JSAbility::Hide()
{
    if (jsAbilityImpl_ == nullptr) {
        HILOG_ERROR(HILOG_MODULE_ACE, "Must trigger Launch first");
        return;
    }
    HILOG_ERROR(HILOG_MODULE_ACE, "LIFECYCLE: JS Ability will be hidden");
    ACE_EVENT_PRINT(MT_ACE_FWK_HIDING, 0);
    JSAbilityImpl *jsAbilityImpl = CastAbilityImpl(jsAbilityImpl_);
    jsAbilityImpl->Hide();
    AsyncTaskManager::GetInstance().SetFront(false);
    ProductAdapter::UpdateRenderTickAcceptable(false);
    isActived_ = false;
}

#ifdef _MINI_MULTI_TASKS_
void JSAbility::OnSaveData(AbilitySlite::AbilitySavedData *data)
{
    if (jsAbilityImpl_ == nullptr) {
        HILOG_ERROR(HILOG_MODULE_ACE, "Must trigger Launch first");
        return;
    }
    JSAbilityImpl *jsAbilityImpl = CastAbilityImpl(jsAbilityImpl_);
    jsAbilityImpl->OnSaveData(data);
}
#endif

void JSAbility::TransferToDestroy()
{
    if (jsAbilityImpl_ == nullptr) {
        HILOG_ERROR(HILOG_MODULE_ACE, "Must trigger Launch first");
        return;
    }

#if (MOCK_JS_ASYNC_WORK != 1)
    // simulator uses the self-implementation for async work, this interface is not included
    JsAsyncWork::SetEnvStatus(false);
#endif
    HILOG_INFO(HILOG_MODULE_ACE, "LIFECYCLE: JS Ability is exiting");
    ACE_EVENT_PRINT(MT_ACE_FWK_DESTROYING, 0);
    AsyncTaskManager::GetInstance().SetFront(false);
    JSAbilityImpl *jsAbilityImpl = CastAbilityImpl(jsAbilityImpl_);
#ifdef ENABLE_PRELOAD_APP // app preload
    // preload seam — the feature may defer the JS environment
    // teardown until after the rendering state has been reset (engine kept alive
    // for the suspended preloaded app); the default keeps the original ordering
    const bool deferCleanup = PreloadSeam::Get()->OnBeforeDestroy();
    if (!deferCleanup) {
        jsAbilityImpl->CleanUp();
    }
#else
    jsAbilityImpl->CleanUp();
#endif
    // Reset render flag or low layer task mutex in case we are during the rendering process,
    // this situation might happen if the destroy function is called outside of JS thread, such as AMS.
    ProductAdapter::UpdateRenderTickAcceptable(false);
    FatalHandler::GetInstance().ResetRendering();
#ifdef ENABLE_PRELOAD_APP // app preload
    if (deferCleanup) {
        jsAbilityImpl->CleanUp();
    }
#endif
    FatalHandler::GetInstance().SetExitingFlag(false);
#if (FEATURE_SCREEN_ON_VISIBLE == 1)
    if (ProductAdapter::SetScreenOnVisible(false) == false) {
        HILOG_ERROR(HILOG_MODULE_ACE, "Fail to recover screen visible property");
    }
#endif
#if (OHOS_ACELITE_PRODUCT_WATCH == 1)
    JsAsyncWork::SetAppQueueHandler(nullptr);
    DftImpl::GetInstance()->RegisterPageReplaced(nullptr);
#endif // OHOS_ACELITE_PRODUCT_WATCH
    delete reinterpret_cast<JSAbilityImpl *>(jsAbilityImpl_);
    jsAbilityImpl_ = nullptr;
    DumpNativeMemoryUsage();
}

void JSAbility::BackPressed()
{
    if (jsAbilityImpl_ == nullptr) {
        HILOG_ERROR(HILOG_MODULE_ACE, "Must trigger Launch first");
        return;
    }

    JSAbilityImpl *jsAbilityImpl = CastAbilityImpl(jsAbilityImpl_);
    jsAbilityImpl->NotifyBackPressed();
}

const char *JSAbility::GetPackageName()
{
    return JsAppContext::GetInstance()->GetCurrentBundleName();
}

// this public interface will be deprecated, only fatal scenario can trigger force destroy
void JSAbility::ForceDestroy()
{
    HILOG_ERROR(HILOG_MODULE_ACE, "ForceDestroy interface is deprecated as JS engine can not run on other task");
}

bool JSAbility::IsRecycled()
{
    return (jsAbilityImpl_ == nullptr);
}

LazyLoadManager *GetLazyLoadManager()
{
    JsAppContext *context = JsAppContext::GetInstance();
    return const_cast<LazyLoadManager *>(context->GetLazyLoadManager());
}

LazyLoadState GetLazyLoadManagerState()
{
    LazyLoadManager *lazyLoadManager = GetLazyLoadManager();
    return lazyLoadManager->GetState();
}

void JSAbility::LazyLoadHandleRenderTick(void *data)
{
    UNUSED(data);
    // double check, if state reseted, break
    LazyLoadState state = GetLazyLoadManagerState();
    if (state == LazyLoadState::INIT || state == LazyLoadState::DONE) {
        return;
    }

    GetLazyLoadManager()->RenderLazyLoadWatcher();
}

void JSAbility::HandleRenderTick()
{
    if (!isActived_) {
        // skip the TE tick if we are not foreground
        ProductAdapter::NotifyRenderEnd();
        errorTickCount_++;
        if ((errorTickCount_ % ERR_TICK_COUNT_TRACE_CTRL) == 1) {
            HILOG_WARN(HILOG_MODULE_ACE, "skip one render tick process since not activated, count[%{public}d]",
                       errorTickCount_);
        }
        if (errorTickCount_ == UINT32_MAX) {
            errorTickCount_ = 0;
        }
        return;
    }

    // reset error tick tracing count
    errorTickCount_ = 0;
    if ((ProductAdapter::IsTEHandlersRegisted()) && !(FatalHandler::GetInstance().IsAppExiting())) {
        FatalHandler::GetInstance().SetTEHandlingFlag(true);
        ProductAdapter::ProcessOneTE();
        // check if state is ready
        if (GetLazyLoadManagerState() == LazyLoadState::READY) {
            JsAsyncWork::DispatchAsyncWork(LazyLoadHandleRenderTick, nullptr);
        }
        FatalHandler::GetInstance().SetTEHandlingFlag(false);
    }
}
} // namespace ACELite
} // namespace OHOS
