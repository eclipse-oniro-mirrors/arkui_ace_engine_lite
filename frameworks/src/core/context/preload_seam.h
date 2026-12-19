/*
 * Copyright (c) 2026 Huawei Device Co., Ltd.
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 * http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

#ifndef OHOS_ACELITE_PRELOAD_SEAM_H
#define OHOS_ACELITE_PRELOAD_SEAM_H

#include <cstdint>
#include "jerryscript.h"

namespace OHOS {
namespace ACELite {

/**
 * app preload seam (Null-Object pattern).
 *
 * The core framework files never know whether the app preload feature is
 * compiled in: every integration point of the launch / eval / cleanup
 * pipelines calls into this interface instead of a preprocessor switch, and
 * the build system decides which implementation is linked:
 *
 * - preload_seam_null.cpp (default): serves the plain base object, whose
 *   inline defaults below answer every question exactly the way the upstream
 *   engine did before the feature existed, so the disabled build behaves
 *   identically to the pristine upstream engine;
 * - frameworks/preload/preload_seam_impl.cpp (compiled when the GN arg
 *   ace_engine_lite_enable_app_preload is true): implements the
 *   whole preload pipeline (bytecode cache, page preloading, suspend/resume).
 *
 * Decision seams return the upstream answer by default, so the caller keeps
 * its original code path; delegate seams are empty by default, so the caller
 * is not affected at all. One method per semantic action, not per code line.
 */
class PreloadSeam {
public:
    /**
     * Defined by preload_seam_null.cpp or preload_seam_impl.cpp, never null.
     */
    static PreloadSeam *Get();

    virtual ~PreloadSeam() = default;

    // ---------------------------- launch phase ----------------------------

    /**
     * Called when the ability framework starts the JS ability. The feature
     * implementation parses the launch marker out of Want.data ("preload");
     * it must tolerate any payload including nullptr. Want.data is a raw
     * (bytes, dataLength) buffer with no NUL-termination guarantee, so the
     * length is passed along and implementations must compare with bounds.
     */
    virtual void OnAbilityStart(const char *wantData, uint16_t dataLength)
    {
        (void)wantData;
        (void)dataLength;
    }

    /**
     * Decides once for the whole launch group whether this launch runs in
     * preload mode: a preload launch yields the render tick and the async
     * work env status until the suspended task is resumed. Returning false
     * keeps the upstream launch sequence untouched.
     */
    virtual bool OnLaunchBegin(const char *abilityPath, const char *bundleName, uint16_t token)
    {
        (void)abilityPath;
        (void)bundleName;
        (void)token;
        return false;
    }

    /**
     * Called before the JS ability teardown starts. Returning true defers
     * the environment cleanup until after the rendering state has been reset,
     * letting the feature keep the engine alive across a suspend/resume
     * cycle. The default keeps the original destroy ordering.
     */
    virtual bool OnBeforeDestroy()
    {
        return false;
    }

    /**
     * Called once the app model has been evaluated and the router object is
     * ready. The feature implementation preloads the configured pages,
     * suspends the task, re-evaluates the app entry on resume and stores the
     * final app model through outModel.
     */
    virtual void OnModelReady(const char *abilityPath, const char *bundleName, jerry_value_t *outModel)
    {
        (void)abilityPath;
        (void)bundleName;
        (void)outModel;
    }

    // ---------------------------- eval pipeline ---------------------------

    /**
     * Intercepts JsAppContext::Eval right after the snapshot version check.
     * When the feature can serve the eval from the bytecode cache (or wants
     * to only generate and store bytecode during the preload phase), it
     * stores the result through outResult and returns true, short-circuiting
     * the upstream snapshot/source execution. Returning false leaves the
     * original evaluation path intact.
     */
    virtual bool ResolveEval(const char *fullPath, const char *jsCode, uint32_t contentLength, bool isAppEval,
                             bool isSnapshotMode, jerry_value_t *outResult)
    {
        (void)fullPath;
        (void)jsCode;
        (void)contentLength;
        (void)isAppEval;
        (void)isSnapshotMode;
        (void)outResult;
        return false;
    }

    // --------------------------- engine lifecycle -------------------------

    /**
     * Called at the head of JsAppEnvironment::InitJsFramework. Returning
     * true skips the engine/framework re-initialization because the feature
     * kept a live engine across an app lifecycle.
     */
    virtual bool OnEngineInit()
    {
        return false;
    }

    /**
     * Called right after the JS framework finished initializing
     * successfully.
     */
    virtual void OnEngineInited() {}

    /**
     * Called at the head of JsAppEnvironment::Cleanup, while the JS engine
     * is still usable, so cached jerry values can be released properly.
     */
    virtual void OnEngineCleanup() {}

    // --------------------------- ability cleanup --------------------------

    /**
     * Called at the head of JSAbilityImpl::CleanUp: the feature unregisters
     * its preload entry and drops the cached app model result, so a stale
     * full-lifecycle model is never reused by the next launch.
     */
    virtual void OnCleanup() {}

    /**
     * Called just before the router object is deleted, while its view tree
     * is still consistent: the feature clears dangling view references.
     */
    virtual void OnBeforeRouterDelete() {}

    // ---------------------------- page lifecycle --------------------------

    /**
     * Called when a history page releases its resources. The feature drops
     * the page's cached run result; it receives the raw paths and performs
     * any relocation itself, keeping the disabled path allocation free.
     */
    virtual void OnPageRelease(const char *appRootPath, const char *jsPagePath)
    {
        (void)appRootPath;
        (void)jsPagePath;
    }

    /**
     * Asked when a page is requested to show while it is already in SHOW
     * state (can happen on the preload resume path where DeliverCreate ran
     * first). Returning true re-shows the page (idempotent view attach);
     * the default keeps the original invalid-state diagnostics.
     */
    virtual bool ShouldReShowOnShowState()
    {
        return false;
    }

    /**
     * Asked before detaching a releasing page's scroll layer from the root
     * view while the whole app is hidden. The default keeps the upstream
     * background guard; the feature may always detach to defend against a
     * blank launcher screen.
     */
    virtual bool ShouldDetachWhenHidden()
    {
        return false;
    }
};
} // namespace ACELite
} // namespace OHOS

#endif // OHOS_ACELITE_PRELOAD_SEAM_H
