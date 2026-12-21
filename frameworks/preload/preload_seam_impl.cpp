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

#include <cstdio>
#include <cstring>
#include "ace_event_error_code.h"
#include "ace_log.h"
#include "bytecode_cache.h"
#include "bytecode_cache_config.h"
#include "fatal_handler.h"
#include "handler.h"
#include "js_app_context.h"
#include "js_app_environment.h"
#include "js_fwk_common.h"
#include "preload_resource.h"
#include "preload_seam.h"
#include "preload_task_adapter.h"
#include "presets/render_module.h"

namespace OHOS {
namespace ACELite {
namespace {

/**
 * Launch-phase state, previously threaded through the JSAbility::Launch /
 * JSAbilityImpl::InitEnvironment signatures and the JsAppContext static
 * isPreloadPhase_. Kept TU-local here: the core files stay untouched.
 */
bool g_pendingPreloadLaunch = false; // OnAbilityStart saw the preload launch marker
bool g_phaseActive = false;         // preload launch in flight (upstream isPreloadPhase_)
bool g_inResumeReEval = false;       // inside the post-resume re-eval of app.js
bool g_engineInitialized = false;   // upstream isInitialized_ (engine kept alive)
int g_preloadMode = BC_PRELOAD_MODE_APP_ONLY; // preload mode of the app being launched

// Mirror of JSAbilityImpl::MarkAppViewModelEvaling (js_ability_impl.cpp):
// the __appVing__ flag gates the framework's data-binding initialization
// while the app model is being (re-)evaluated. Cannot call the private
// member from here, so the same jerry global property is set directly.
void MarkAppViewModelEvaling(bool evaling)
{
    jerry_value_t propNameValue = jerry_create_string(reinterpret_cast<const jerry_char_t *>("__appVing__"));
    jerry_value_t globalObject = jerry_get_global_object();
    jerry_value_t evalingValue = jerry_create_boolean(evaling);
    jerry_release_value(jerry_set_property(globalObject, propNameValue, evalingValue));
    jerry_release_value(evalingValue);
    jerry_release_value(propNameValue);
    jerry_release_value(globalObject);
}

void SaveStyleSheet(jerry_value_t viewModel)
{
    jerry_value_t styleSheet = RenderModule::GetLastStyleSheet();
    if (!IS_UNDEFINED(styleSheet) && !IS_UNDEFINED(viewModel) && !jerry_value_is_error(viewModel)) {
        jerry_value_t setVal = jerryx_set_property_str(viewModel, "$styleSheet", styleSheet);
        jerry_release_value(setVal);
    }
    RenderModule::ResetLastStyleSheet();
}

void RestoreStyleSheet(jerry_value_t viewModel)
{
    if (IS_UNDEFINED(viewModel) || jerry_value_is_error(viewModel)) {
        return;
    }
    jerry_value_t styleSheet = jerryx_get_property_str(viewModel, "$styleSheet");
    if (!IS_UNDEFINED(styleSheet)) {
        AppStyleManager *manager = const_cast<AppStyleManager *>(JsAppContext::GetInstance()->GetStyleManager());
        if (manager != nullptr) {
            manager->InitStyleSheet(styleSheet);
        }
    }
    jerry_release_value(styleSheet);
}

// preload the configured pages of the app (mode >=
// WITH_PAGES) into the bytecode cache, before the task suspends.
static void PreloadConfiguredPages(const char *abilityPath, const char *bundleName, int preloadMode)
{
    const PreloadAppConfig *appCfg = BCCacheConfigFindApp(bundleName);
    if ((appCfg == nullptr) || (preloadMode < BC_PRELOAD_MODE_WITH_PAGES)) {
        HILOG_INFO(HILOG_MODULE_ACE, "Preload: mode=%d, skipping page preload\n", preloadMode);
        return;
    }
    const char * const pageSuffix = JsAppEnvironment::GetInstance()->IsSnapshotMode() ? ".bc" : ".js";
    for (int i = 0; i < appCfg->preloadPageCount; i++) {
        if (BytecodeCache::GetInstance()->IsFull()) {
            HILOG_INFO(HILOG_MODULE_ACE, "Preload: cache full, skip remaining pages\n");
            break;
        }
        // resource gating (memory only — the CPU gate is
        // evaluated by the ability manager before the task is created):
        // stop preloading further pages when available memory drops below
        // the watermark. Pages already cached stay; the app task continues
        // to suspend normally.
        if (!PreloadResourceMemOk()) {
            HILOG_INFO(HILOG_MODULE_ACE, "Preload: memory low, stop page preload\n");
            break;
        }
        char pageFileName[BC_CACHE_MAX_PATH_LEN];
        if (snprintf_s(pageFileName, sizeof(pageFileName), sizeof(pageFileName), "%s%s",
                       appCfg->preloadPages[i], pageSuffix) < 0) {
            continue;
        }
        char *pageFullPath = RelocateJSSourceFilePath(abilityPath, pageFileName);
        if (pageFullPath == nullptr) {
            continue;
        }
        HILOG_INFO(HILOG_MODULE_ACE, "Preload: loading page %s (mode=%d)\n", pageFullPath, preloadMode);
        jerry_value_t result = JsAppContext::GetInstance()->Eval(pageFullPath, strlen(pageFullPath),
                                                                 false);
        if (!IS_UNDEFINED(result) && !jerry_value_is_error(result)) {
            jerry_release_value(result);
        }
        ace_free(pageFullPath);
    }
}

// Cache-aware eval helpers — ported from the original JsAppContext methods.
// Pages (isAppEval=false) always re-run jerry_run; only app.js (isAppEval=true)
// caches its result and skips re-run on resume.

jerry_value_t EvalSnapshotFromCache(const char *fullPath, bool isPreload)
{
    jerry_value_t viewModel = UNDEFINED;
    void *cached = const_cast<void *>(BytecodeCache::GetInstance()->Find(fullPath));
    if (cached == nullptr) {
        return UNDEFINED;
    }
    if (BytecodeCache::GetInstance()->IsAlreadyRun(fullPath)) {
        HILOG_INFO(HILOG_MODULE_ACE, "[ACE] Snapshot(skip re-run) %s", fullPath);
        // The cache holds its own reference (MarkRun acquired). Returning the
        // raw cached value hands the caller a reference it does not own: on
        // page destroy the caller-side releases drive refcount to zero while
        // the entry still points at the freed object (use-after-free).
        jerry_value_t cachedResult = static_cast<jerry_value_t>(reinterpret_cast<uintptr_t>(
            BytecodeCache::GetInstance()->GetCachedResult(fullPath)));
        viewModel = jerry_acquire_value(cachedResult);
        RestoreStyleSheet(viewModel);
    } else if (!isPreload) {
        viewModel = jerry_run_loaded_snapshot(cached);
        HILOG_INFO(HILOG_MODULE_ACE, "[ACE] Snapshot(run) err=%d %s", jerry_value_is_error(viewModel), fullPath);
        // RUN_AND_CACHE (review.md 8.3): the run result is cached for reuse.
        // The phase gate is removed (mode 3 warm-up results are the cache);
        // the error gate is mandatory: an error value must never be MarkRun,
        // otherwise every later "skip re-run" returns the error and the page
        // can never self-heal by re-running.
        if (!jerry_value_is_error(viewModel)) {
            BytecodeCache::GetInstance()->MarkRun(fullPath, reinterpret_cast<void *>(
                static_cast<uintptr_t>(viewModel)));
        }
        SaveStyleSheet(viewModel);
    }
    return viewModel;
}

jerry_value_t EvalSnapshotCacheMiss(const char *fullPath, const char *jsCode, uint32_t contentLength,
                                    bool isPreload)
{
    jerry_value_t viewModel = UNDEFINED;
    void *bytecode = jerry_load_snapshot(reinterpret_cast<const uint32_t *>(jsCode), contentLength, 0,
                                         JERRY_SNAPSHOT_EXEC_COPY_DATA);
    bool shouldCache = (isPreload || g_phaseActive);
    if (bytecode != nullptr) {
        if (shouldCache) {
            BytecodeCache::GetInstance()->Put(fullPath, bytecode, true);
        }
        if (!isPreload) {
            viewModel = jerry_run_loaded_snapshot(bytecode);
            HILOG_INFO(HILOG_MODULE_ACE, "[ACE] Snap(miss,run) err=%d %s", jerry_value_is_error(viewModel),
                       fullPath);
            // RUN_AND_CACHE (review.md 8.3): cache the run result so later
            // visits take "skip re-run". Error values must never be cached
            // (a cached error is returned forever with no self-heal re-run).
            if (shouldCache && !jerry_value_is_error(viewModel)) {
                BytecodeCache::GetInstance()->MarkRun(fullPath, reinterpret_cast<void *>(
                    static_cast<uintptr_t>(viewModel)));
            }
            SaveStyleSheet(viewModel);
        }
    } else {
        HILOG_INFO(HILOG_MODULE_ACE, "[ACE] Snap(miss,load) %s", fullPath);
    }
    if (!shouldCache && bytecode != nullptr) {
        // Parsed function not cached; release it (jerry_run_loaded_snapshot
        // created a separate ref). Runtime eval of non-preloaded pages uses
        // COPY_DATA — the whole compiled page snapshot is copied into the JS
        // heap. Without this deref the loaded-snapshot handle reference never
        // drops and the copy leaks on every entry (heap exhaustion).
        // jerry_deref_loaded_snapshot only drops the handle's own reference;
        // the run result's closures hold separate references, so live pages
        // are unaffected (same lifecycle the BytecodeCache ReleaseEntry path
        // relies on).
        jerry_deref_loaded_snapshot(bytecode);
    }
    return viewModel;
}

jerry_value_t EvalSourceFromCache(const char *fullPath, bool isPreload)
{
    jerry_value_t viewModel = UNDEFINED;
    void *cached = const_cast<void *>(BytecodeCache::GetInstance()->Find(fullPath));
    if (cached == nullptr) {
        return UNDEFINED;
    }
    if (BytecodeCache::GetInstance()->IsAlreadyRun(fullPath)) {
        HILOG_INFO(HILOG_MODULE_ACE, "[ACE] Source(skip re-run) %s", fullPath);
        // Acquire before returning, same as the Snapshot path.
        jerry_value_t cachedResult = static_cast<jerry_value_t>(reinterpret_cast<uintptr_t>(
            BytecodeCache::GetInstance()->GetCachedResult(fullPath)));
        viewModel = jerry_acquire_value(cachedResult);
        RestoreStyleSheet(viewModel);
    } else if (!isPreload) {
        viewModel = jerry_run(static_cast<jerry_value_t>(reinterpret_cast<uintptr_t>(cached)));
        HILOG_INFO(HILOG_MODULE_ACE, "[ACE] Source(run) err=%d undef=%d %s", jerry_value_is_error(viewModel),
                   jerry_value_is_undefined(viewModel), fullPath);
        // RUN_AND_CACHE (review.md 8.3): the run result is cached for reuse.
        // The phase gate is removed (mode 3 warm-up results are the cache);
        // the error gate is mandatory: an error value must never be MarkRun,
        // otherwise every later "skip re-run" returns the error and the page
        // can never self-heal by re-running.
        if (!jerry_value_is_error(viewModel)) {
            BytecodeCache::GetInstance()->MarkRun(fullPath, reinterpret_cast<void *>(
                static_cast<uintptr_t>(viewModel)));
        }
        SaveStyleSheet(viewModel);
    }
    return viewModel;
}

jerry_value_t EvalSourceCacheMiss(const char *fullPath, size_t fullPathLength, const char *jsCode,
                                  uint32_t contentLength, bool isPreload)
{
    jerry_value_t viewModel = UNDEFINED;
    jerry_value_t retValue = jerry_parse(reinterpret_cast<const jerry_char_t *>(fullPath), fullPathLength,
                                         reinterpret_cast<const jerry_char_t *>(jsCode), contentLength,
                                         JERRY_PARSE_NO_OPTS);
    if (jerry_value_is_error(retValue)) {
        ACE_ERROR_CODE_PRINT(EXCE_ACE_ROUTER_REPLACE_FAILED, EXCE_ACE_PAGE_JS_EVAL_FAILED);
        PrintErrorMessage(retValue);
        jerry_release_value(retValue);
        return UNDEFINED;
    }
    bool shouldCache = (isPreload || g_phaseActive);
    if (shouldCache) {
        BytecodeCache::GetInstance()->Put(fullPath, reinterpret_cast<void *>(retValue), false);
    }
    if (!isPreload) {
        viewModel = jerry_run(retValue);
        HILOG_INFO(HILOG_MODULE_ACE, "[ACE] Source(miss,run) err=%d undef=%d %s", jerry_value_is_error(viewModel),
                   jerry_value_is_undefined(viewModel), fullPath);
        // RUN_AND_CACHE (review.md 8.3): cache the run result so later visits
        // take "skip re-run". Error values must never be cached (a cached
        // error is returned forever with no self-heal re-run).
        if (shouldCache && !jerry_value_is_error(viewModel)) {
            BytecodeCache::GetInstance()->MarkRun(fullPath, reinterpret_cast<void *>(
                static_cast<uintptr_t>(viewModel)));
        }
        SaveStyleSheet(viewModel);
    } else {
        HILOG_INFO(HILOG_MODULE_ACE, "[ACE] Source(miss,parse) %s", fullPath);
    }
    if (!shouldCache) {
        jerry_release_value(retValue);
    }
    return viewModel;
}

} // namespace

/**
 * Enabled implementation of the preload seam. Compiled only when
 * ace_engine_lite_enable_app_preload is true (see ace_lite.gni);
 * the disabled build links preload_seam_null.cpp instead, whose base answers
 * keep the engine on its upstream behavior.
 */
class PreloadSeamImpl final : public PreloadSeam {
public:
    PreloadSeamImpl() = default;
    ~PreloadSeamImpl() override = default;

    void OnAbilityStart(const char *wantData, uint16_t dataLength) override
    {
        // Want.data is a raw (bytes, length) buffer with no NUL guarantee,
        // so the marker is matched with an exact-length memcmp instead of
        // strcmp (which could run past the buffer). The expected length is
        // sizeof(magic) — the string including its terminating NUL — which
        // is exactly what the ability-manager side sends (strlen + 1). This
        // also rejects payloads that merely start with the marker.
        const uint16_t magicLen = static_cast<uint16_t>(sizeof(PRELOAD_WANT_DATA_MAGIC));
        g_pendingPreloadLaunch = (wantData != nullptr) && (dataLength == magicLen) &&
                                 (memcmp(wantData, PRELOAD_WANT_DATA_MAGIC, dataLength) == 0);
    }

    bool OnLaunchBegin(const char *abilityPath, const char *bundleName, uint16_t token) override
    {
        (void)abilityPath;
        (void)token;
        // A stale exiting flag from a previous force-killed app would make the
        // async work dispatch reject everything with "app is exiting" — clear
        // it on every launch (upstream behavior fix, unconditional here).
        FatalHandler::GetInstance().SetExitingFlag(false);
        const bool isPreload = g_pendingPreloadLaunch;
        g_pendingPreloadLaunch = false;
        if (!isPreload) {
            // A normal launch must not inherit the previous preload's state:
            // OnPageRelease keys on g_preloadMode and OnModelReady on
            // g_phaseActive — a residue from an earlier preload launch in
            // this process would misroute both (a normal app would keep
            // RUN_AND_CACHE results of destroyed pages, or be misread as a
            // preload launch and re-evaluated).
            g_phaseActive = false;
            g_preloadMode = BC_PRELOAD_MODE_APP_ONLY;
            return false;
        }
        g_phaseActive = true;
        const PreloadAppConfig *appCfg = BCCacheConfigFindApp(bundleName);
        g_preloadMode = (appCfg != nullptr) ? appCfg->preloadMode : BC_PRELOAD_MODE_APP_ONLY;
        HILOG_ERROR(HILOG_MODULE_ACE, "Preload: mode=%d, appIsPreload=%d", g_preloadMode,
                    isPreload && (g_preloadMode != BC_PRELOAD_MODE_RUN_AND_CACHE));
        return true;
    }

    bool OnBeforeDestroy() override
    {
        // Defer the JS environment teardown until after the rendering state
        // has been reset: the engine must stay alive for the suspended
        // preloaded app (upstream ordering fix).
        return true;
    }

    void OnModelReady(const char *abilityPath, const char *bundleName, jerry_value_t *outModel) override
    {
        if (!g_phaseActive) {
            return; // normal launch: nothing to do
        }
        // Part 1 — preload the configured pages (mode >= WITH_PAGES).
        PreloadConfiguredPages(abilityPath, bundleName, g_preloadMode);
        // Part 2 — suspend the task; blocks here until the ability manager
        // resumes it (user clicked the app). A suspend failure continues as a
        // normal start — the ability must never die inside the launch group.
        HILOG_INFO(HILOG_MODULE_ACE, "Preload: bytecode loaded, suspending task\n");
        bool suspendOk = PreloadTaskAdapterSuspend(bundleName);
        if (suspendOk) {
            HILOG_INFO(HILOG_MODULE_ACE, "Preload: task resumed, starting normal execution\n");
        } else {
            HILOG_ERROR(HILOG_MODULE_ACE, "Preload: suspend failed, continuing as normal start\n");
        }
        // Part 3 — re-evaluate the app entry with the full environment: the
        // preload-phase model is a warm-up only; the resumed model carries
        // the complete side effects and replaces it unconditionally.
        const char * const resumeAppJsName = (JsAppEnvironment::GetInstance()->IsSnapshotMode()) ? "app.bc" : "app.js";
        char *resumeFullPath = RelocateJSSourceFilePath(abilityPath, resumeAppJsName);
        if (resumeFullPath != nullptr) {
            g_inResumeReEval = true;
            MarkAppViewModelEvaling(true);
            // Release the warm-up model before overwriting the slot: it is an
            // acquired reference, and the destroy path releases only the
            // final value (UNDEFINED carries no reference).
            if (!IS_UNDEFINED(*outModel)) {
                jerry_release_value(*outModel);
            }
            *outModel = JsAppContext::GetInstance()->Eval(resumeFullPath, strlen(resumeFullPath), true);
            MarkAppViewModelEvaling(false);
            g_inResumeReEval = false;
            ace_free(resumeFullPath);
        }
        g_phaseActive = false;
    }

    bool ResolveEval(const char *fullPath, const char *jsCode, uint32_t contentLength, bool isAppEval,
                     bool isSnapshotMode, jerry_value_t *outResult) override
    {
        (void)isAppEval;
        // Effective preload semantics: a preload-phase eval that is not the
        // post-resume re-eval, for an app not configured as RUN_AND_CACHE
        // (RUN_AND_CACHE runs the script during preload and caches the result).
        const bool isPreload = g_phaseActive && !g_inResumeReEval &&
                               (g_preloadMode != BC_PRELOAD_MODE_RUN_AND_CACHE);
        HILOG_INFO(HILOG_MODULE_ACE, "[ACE] Eval(app=%d, preload=%d, snap=%d) %s", isAppEval, isPreload,
                   isSnapshotMode ? 1 : 0, fullPath);
        jerry_value_t viewModel = UNDEFINED;
        if (isSnapshotMode) {
            void *cached = const_cast<void *>(BytecodeCache::GetInstance()->Find(fullPath));
            if (cached != nullptr) {
                viewModel = EvalSnapshotFromCache(fullPath, isPreload);
            } else {
                viewModel = EvalSnapshotCacheMiss(fullPath, jsCode, contentLength, isPreload);
            }
        } else {
            void *cached = const_cast<void *>(BytecodeCache::GetInstance()->Find(fullPath));
            if (cached != nullptr) {
                viewModel = EvalSourceFromCache(fullPath, isPreload);
            } else {
                viewModel = EvalSourceCacheMiss(fullPath, strlen(fullPath), jsCode, contentLength, isPreload);
            }
        }
        *outResult = viewModel;
        return true;
    }

    bool OnEngineInit() override
    {
        if (g_engineInitialized) {
            return true; // engine kept alive across app lifecycles — skip re-init
        }
        const BCCacheConfig *cfg = BCCacheConfigGetInstance();
        int maxPages = (cfg->maxCachedPages > 0) ? cfg->maxCachedPages : BC_DEFAULT_MAX_CACHED_PAGES;
        BytecodeCache::GetInstance()->SetMaxSize(static_cast<uint8_t>(maxPages));
        return false;
    }

    void OnEngineInited() override
    {
        g_engineInitialized = true;
    }

    void OnEngineCleanup() override
    {
        // Release the captured styleSheet while the engine is still alive:
        // SaveStyleSheet resets it after every eval, but an interrupted eval
        // can leave it acquired — a stale handle must not survive into the
        // next engine generation (InitStyleSheet would release a dangling value).
        RenderModule::ResetLastStyleSheet();
        BytecodeCache::GetInstance()->Clear();
        g_engineInitialized = false;
        // Same hygiene for the launch state machine: no residue may survive
        // into the next engine generation either.
        g_phaseActive = false;
        g_preloadMode = BC_PRELOAD_MODE_APP_ONLY;
    }

    void OnCleanup() override
    {
        const JsAppContext *appContext = JsAppContext::GetInstance();
        const char *bundleName = appContext->GetCurrentBundleName();
        if (bundleName != nullptr) {
            PreloadTaskAdapterUnregister(bundleName);
        }
        // Drop the cached app.js/app.bc run result on ability cleanup,
        // otherwise the next launch "skip re-run" reuses the app model that
        // already completed a full lifecycle (onCreate/onDestroy).
        const char *abilityPath = appContext->GetCurrentAbilityPath();
        if ((abilityPath != nullptr) && (strlen(abilityPath) != 0)) {
            const char * const appJsName =
                (JsAppEnvironment::GetInstance()->IsSnapshotMode()) ? "app.bc" : "app.js";
            char *appFilePath = RelocateJSSourceFilePath(abilityPath, appJsName);
            if (appFilePath != nullptr) {
                BytecodeCache::GetInstance()->ClearResultBothSuffixes(appFilePath);
                ace_free(appFilePath);
            }
        }
        // RUN_AND_CACHE page results survive router destroy (OnPageRelease),
        // but must not outlive the ability: the next session's "skip re-run"
        // would return a model from a completed app lifecycle. Bytecode stays.
        BytecodeCache::GetInstance()->ClearAllResults();
    }

    void OnBeforeRouterDelete() override
    {
        // Clear FatalHandler's pageRootView reference before ~Router frees it.
        // Do NOT call RootView::RemoveAll() here — it would also remove the
        // launcher's views from the process-wide RootView singleton, leaving
        // a blank screen when the user returns to desktop. The isEntireHidden_
        // fix (ShouldDetachWhenHidden below) already ensures the app's page
        // views are properly detached before being freed.
        FatalHandler::GetInstance().SetCurrentPageRootView(nullptr);
    }

    void OnPageRelease(const char *appRootPath, const char *jsPagePath) override
    {
        char *pageFilePath = RelocateJSSourceFilePath(appRootPath, jsPagePath);
        HILOG_INFO(HILOG_MODULE_ACE, "[ACE] ReleaseHistory: jsPagePath_=%s, pageFilePath=%s",
                   jsPagePath != nullptr ? jsPagePath : "(null)",
                   pageFilePath != nullptr ? pageFilePath : "(null)");
        if (pageFilePath != nullptr) {
            if (g_preloadMode != BC_PRELOAD_MODE_RUN_AND_CACHE) {
                // jsPagePath may carry the opposite suffix (.bc/.js) of the actual
                // cache key (EvaluateFile rewrites the suffix in place when the
                // primary file is missing). Clear both variants, otherwise the
                // entry survives with alreadyRun=true and the next visit
                // "skip re-run" returns the stale viewModel of the destroyed page.
                BytecodeCache::GetInstance()->ClearResultBothSuffixes(pageFilePath);
            } else {
                // RUN_AND_CACHE (review.md 8.3): the page run result survives
                // router destroy so EVERY entry takes "skip re-run". MarkRun
                // holds the cache's own acquired reference, and the next visit
                // re-renders by re-invoking $render (the model does not own
                // the freed component tree). Cross-session hygiene lives in
                // OnCleanup (ClearAllResults).
                // R19 (artinchip 14.txt) crashed on this reuse pattern in the
                // pre-seam build — repeated enter/exit + memory pressure board
                // testing is the hard gate for this behavior.
                HILOG_INFO(HILOG_MODULE_ACE, "[ACE] RUN_AND_CACHE keeps page result %s", pageFilePath);
            }
            ace_free(pageFilePath);
        }
    }

    bool ShouldReShowOnShowState() override
    {
        // DeliverCreate already transitioned the state machine to SHOW on the
        // resume path; re-show ensures RootView attachment and visibility
        // (idempotent: ScrollLayer::Show checks GetParent == nullptr).
        return true;
    }

    bool ShouldDetachWhenHidden() override
    {
        // Always detach the releasing page's scroll layer from the root view,
        // even when the whole app is hidden: the launcher shares the root
        // view, a dangling attachment leaves a blank screen on return.
        return true;
    }
};

PreloadSeam *PreloadSeam::Get()
{
    static PreloadSeamImpl instance;
    return &instance;
}
} // namespace ACELite
} // namespace OHOS
