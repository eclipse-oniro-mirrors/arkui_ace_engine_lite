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

#include "video_component_tdd_test.h"
#include "acelite_config.h"
#include "js.h"
#include "js_app_environment.h"
#include "js_fwk_common.h"
#include "panel_view.h"
#include "securec.h"
#include "video_component.h"
#include "video_view.h"

#if (FEATURE_COMPONENT_VIDEO == 1)
namespace OHOS {
namespace ACELite {

// only used as a test string, no file operation is performed on it
static const char * const VIDEO_SRC = "/userdata/video/test.mp4";
// reference UI geometry of the board screen (landscape 960x480)
static constexpr int16_t TEST_ROOT_WIDTH = 960;
static constexpr int16_t TEST_ROOT_HEIGHT = 480;

static void SetStrAttr(const jerry_value_t obj, const char * const key, const char * const value)
{
    jerry_value_t keyId = jerry_create_string(reinterpret_cast<const jerry_char_t *>(key));
    jerry_value_t valueId = jerry_create_string(reinterpret_cast<const jerry_char_t *>(value));
    jerry_set_property(obj, keyId, valueId);
    jerry_release_value(keyId);
    jerry_release_value(valueId);
}

static void SetBoolAttr(const jerry_value_t obj, const char * const key, const bool value)
{
    jerry_value_t keyId = jerry_create_string(reinterpret_cast<const jerry_char_t *>(key));
    jerry_value_t valueId = jerry_create_boolean(value);
    jerry_set_property(obj, keyId, valueId);
    jerry_release_value(keyId);
    jerry_release_value(valueId);
}

static void SetNumStyle(const jerry_value_t obj, const char * const key, const int32_t value)
{
    jerry_value_t keyId = jerry_create_string(reinterpret_cast<const jerry_char_t *>(key));
    jerry_value_t valueId = jerry_create_number(value);
    jerry_set_property(obj, keyId, valueId);
    jerry_release_value(keyId);
    jerry_release_value(valueId);
}

// bind no-op JS functions for the given private event names on a global "on" object
static jerry_value_t BindPrivateEvents(const jerry_value_t glob, const char * const * const names, uint8_t count)
{
    jerry_value_t onObj = jerry_create_object();
    for (uint8_t i = 0; i < count; i++) {
        const char * const snippet = "(function(){})";
        jerry_value_t func = jerry_eval(reinterpret_cast<const jerry_char_t *>(snippet), strlen(snippet),
                                        JERRY_PARSE_NO_OPTS);
        jerry_value_t keyId = jerry_create_string(reinterpret_cast<const jerry_char_t *>(names[i]));
        jerry_set_property(onObj, keyId, func);
        jerry_release_value(keyId);
        jerry_release_value(func);
    }
    jerry_value_t keyOn = jerry_create_string(reinterpret_cast<const jerry_char_t *>("on"));
    jerry_set_property(glob, keyOn, onObj);
    jerry_release_value(keyOn);
    return onObj;
}

static void UnbindPrivateEvents(const jerry_value_t glob, jerry_value_t &onObj)
{
    jerry_value_t keyOn = jerry_create_string(reinterpret_cast<const jerry_char_t *>("on"));
    jerry_delete_property(glob, keyOn);
    jerry_release_value(keyOn);
    if (onObj != UNDEFINED) {
        jerry_release_value(onObj);
        onObj = UNDEFINED;
    }
}

// eval a JS snippet and return the resulting jerry value
static jerry_value_t EvalSnippet(const char * const src)
{
    return jerry_eval(reinterpret_cast<const jerry_char_t *>(src), strlen(src), JERRY_PARSE_NO_OPTS);
}

// plant a fake page viewModel as global.$root (production finish/error
// callbacks bind the page viewModel as "this")
static jerry_value_t PlantFakeRoot(const jerry_value_t glob)
{
    jerry_value_t rootObj = jerry_create_object();
    jerry_value_t keyRoot = jerry_create_string(reinterpret_cast<const jerry_char_t *>("$root"));
    jerry_set_property(glob, keyRoot, rootObj);
    jerry_release_value(keyRoot);
    return rootObj;
}

static void ReleaseFakeRoot(const jerry_value_t glob, jerry_value_t &rootObj)
{
    jerry_value_t keyRoot = jerry_create_string(reinterpret_cast<const jerry_char_t *>("$root"));
    jerry_delete_property(glob, keyRoot);
    jerry_release_value(keyRoot);
    jerry_release_value(rootObj);
    rootObj = UNDEFINED;
}

// negative control + fixed path: the historical UNDEFINED context must throw
// (documents the bug), the OnRoot path must run the handler and land
// this.statusLabel on the fake page viewModel
static bool RootContextFixed(const jerry_value_t finisher, const jerry_value_t rootObj)
{
    jerry_value_t oldResult = CallJSFunction(finisher, UNDEFINED, nullptr, 0);
    bool oldThrew = jerry_value_is_error(oldResult);
    jerry_release_value(oldResult);

    jerry_value_t newResult = CallJSFunctionOnRoot(finisher, nullptr, 0);
    bool newOk = !jerry_value_is_error(newResult);
    jerry_release_value(newResult);

    jerry_value_t landed = jerryx_get_property_str(rootObj, "statusLabel");
    bool valueOk = jerry_value_is_number(landed) && (jerry_get_number_value(landed) == 42.0);
    jerry_release_value(landed);
    printf("[Test Case] [VideoComponentTest013] context: oldThrew=%d newOk=%d valueOk=%d\n",
           static_cast<int>(oldThrew), static_cast<int>(newOk), static_cast<int>(valueOk));
    return oldThrew && newOk && valueOk;
}

// hammer the exception pipeline with a strict handler on the given context:
// every round throws and runs the full error dump path
static void RunExceptionStorm(const jerry_value_t func, const jerry_value_t context, const int32_t rounds)
{
    for (int32_t i = 0; i < rounds; i++) {
        CallJSFunctionAutoRelease(func, context, nullptr, 0);
    }
}

// hammer the OnRoot call path with a handler that throws regardless of the
// context, so the full error dump pipeline runs per round
static void RunOnRootExceptionStorm(const jerry_value_t func, const int32_t rounds)
{
    for (int32_t i = 0; i < rounds; i++) {
        jerry_release_value(CallJSFunctionOnRoot(func, nullptr, 0));
    }
}

// hammer the src-swap watcher tail: real {el, attr} options object and a
// fresh value string per round, exactly the native chain the JS Observer runs
static void RunSrcSwapWatcherStorm(const jerry_value_t watcherFn, const jerry_value_t options,
                                   const jerry_value_t lastValue, const int32_t rounds)
{
    for (int32_t i = 0; i < rounds; i++) {
        char swapSrc[32] = {0};
        if (snprintf_s(swapSrc, sizeof(swapSrc), sizeof(swapSrc) - 1, "/swapsrc/%d", i) < 0) {
            continue;
        }
        jerry_value_t value = jerry_create_string(reinterpret_cast<const jerry_char_t *>(swapSrc));
        jerry_value_t args[ARG_LENGTH_WATCHER_CALLBACK] = {value, lastValue, options};
        jerry_release_value(jerry_call_function(watcherFn, UNDEFINED, args, ARG_LENGTH_WATCHER_CALLBACK));
        jerry_release_value(value);
    }
}

// hammer the $refs method bridge (JSObject::Call property lookup + native call)
static void RunMethodBridgeStorm(const jerry_value_t element, const char * const method, const int32_t rounds)
{
    for (int32_t i = 0; i < rounds; i++) {
        jerry_release_value(JSObject::Call(element, method));
    }
}

VideoComponentTddTest::VideoComponentTddTest()
    : objGlob(UNDEFINED),
      objAttrs(UNDEFINED),
      objStaticStyle(UNDEFINED) {}

void VideoComponentTddTest::SetUp()
{
    printf("ACELiteVideoComponentTest setup");
    JsAppEnvironment *appJsEnv = JsAppEnvironment::GetInstance();
    appJsEnv->InitJsFramework();

    objGlob = jerry_get_global_object();

    jerry_value_t keyAttrs = jerry_create_string(reinterpret_cast<const jerry_char_t *>("attrs"));
    objAttrs = jerry_create_object();
    jerry_set_property(objGlob, keyAttrs, objAttrs);
    jerry_release_value(keyAttrs);

    jerry_value_t keyStaticStyle = jerry_create_string(reinterpret_cast<const jerry_char_t *>("staticStyle"));
    objStaticStyle = jerry_create_object();
    jerry_set_property(objGlob, keyStaticStyle, objStaticStyle);
    jerry_release_value(keyStaticStyle);
    rootComponentMock_.PrepareRootContainer();
}

void VideoComponentTddTest::TearDown()
{
    // objAttrs/objStaticStyle are deliberately NOT released here: the next SetUp
    // overwrites the same "attrs"/"staticStyle" properties on the global object
    // (the property table retires the old value), and the stale handles are
    // harmless orphans of this one-shot TDD door binary. Add jerry_release_value
    // calls here if the suite is ever run repeatedly within one process.
    // The "on" object is different: only event cases plant it, so those cases
    // unbind it themselves via UnbindPrivateEvents.
    // The style registry is the one leftover that never resets itself
    // (JsAppContext is a cross-case singleton whose style records only
    // accumulate), so it must be cleared here — mirroring the real page
    // teardown in js_page_state_machine.cpp (appContext_->ReleaseStyles).
    JsAppContext::GetInstance()->ReleaseStyles();
}

static Component *CreateVideoComponent(const jerry_value_t glob)
{
    jerry_value_t children = jerry_create_null();
    uint16_t componentNameId = KeyParser::ParseKeyId("video", strlen("video"));
    Component *component = ComponentFactory::CreateComponent(componentNameId, glob, children);
    return component;
}

static void ReleaseComponent(Component *&component)
{
    if (component != nullptr) {
        component->Release();
        delete component;
        component = nullptr;
    }
}

/**
 * @tc.name: Component_Video_Attr_Test_001
 * @tc.desc: Verify the video component can be created with only the src attribute and
 *           renders a VideoView root with a native panel attached.
 */
void VideoComponentTddTest::VideoComponentTest001()
{
    TDD_CASE_BEGIN();
    /**
     * @tc.steps: step1. create video component with src attribute only.
     */
    SetStrAttr(objAttrs, "src", VIDEO_SRC);

    Component *component = CreateVideoComponent(objGlob);
    if (component == nullptr) {
        printf("[Test Case] [VideoComponentTest001] FAILED: component is null\n");
        EXPECT_NE(nullptr, component);
        TDD_CASE_END();
        return;
    }
    rootComponentMock_.RenderComponent(*component);

    UIView *rootView = component->GetComponentRootView();
    // no pointer adjustment is performed: safe only because FlexLayout
    // (the UIView branch) is VideoView's first base, see video_view.h
    VideoView *videoView = reinterpret_cast<VideoView *>(rootView);
    bool viewValid = (rootView != nullptr) && (videoView->GetPanelView() != nullptr);
    // strong assert: the src attribute landed in the view
    bool srcOk = viewValid && (videoView->GetVideoSrc() != nullptr) &&
                 (strcmp(videoView->GetVideoSrc(), VIDEO_SRC) == 0);
    if (viewValid && srcOk) {
        printf("[Test Case] [VideoComponentTest001] PASSED\n");
    } else {
        printf("[Test Case] [VideoComponentTest001] FAILED\n");
    }
    /**
     * @tc.expected: step1. the component renders, the native panel exists and
     *               the src attribute reached the view unchanged.
     */
    EXPECT_NE(nullptr, rootView);
    EXPECT_NE(nullptr, videoView->GetPanelView());
    if (viewValid) {
        EXPECT_EQ(0, strcmp(videoView->GetVideoSrc(), VIDEO_SRC));
    }
    ReleaseComponent(component);
    TDD_CASE_END();
}

/**
 * @tc.name: Component_Video_Attr_Test_002
 * @tc.desc: Verify controls=false hides the native control panel.
 */
void VideoComponentTddTest::VideoComponentTest002()
{
    TDD_CASE_BEGIN();
    /**
     * @tc.steps: step1. create video component with controls=false.
     */
    SetStrAttr(objAttrs, "src", VIDEO_SRC);
    SetBoolAttr(objAttrs, "controls", false);

    Component *component = CreateVideoComponent(objGlob);
    if (component == nullptr) {
        printf("[Test Case] [VideoComponentTest002] FAILED: component is null\n");
        EXPECT_NE(nullptr, component);
        TDD_CASE_END();
        return;
    }
    rootComponentMock_.RenderComponent(*component);

    VideoView *videoView = reinterpret_cast<VideoView *>(component->GetComponentRootView());
    const PanelView *panel = (videoView != nullptr) ? videoView->GetPanelView() : nullptr;
    bool panelHidden = (panel != nullptr) && !panel->IsVisible();
    if (panelHidden) {
        printf("[Test Case] [VideoComponentTest002] PASSED\n");
    } else {
        printf("[Test Case] [VideoComponentTest002] FAILED\n");
    }
    /**
     * @tc.expected: step1. the native panel is hidden when controls=false.
     */
    EXPECT_NE(nullptr, panel);
    EXPECT_EQ(false, panel->IsVisible());
    ReleaseComponent(component);
    TDD_CASE_END();
}

/**
 * @tc.name: Component_Video_Attr_Test_003
 * @tc.desc: Verify loop/autoplay attribute dispatch keeps the component alive
 *           (regression guard for the SetPrivateAttribute switch).
 */
void VideoComponentTddTest::VideoComponentTest003()
{
    TDD_CASE_BEGIN();
    /**
     * @tc.steps: step1. create video component with loop=true and autoplay=true.
     */
    SetStrAttr(objAttrs, "src", VIDEO_SRC);
    SetBoolAttr(objAttrs, "loop", true);
    SetBoolAttr(objAttrs, "autoplay", true);

    Component *component = CreateVideoComponent(objGlob);
    if (component == nullptr) {
        printf("[Test Case] [VideoComponentTest003] FAILED: component is null\n");
        EXPECT_NE(nullptr, component);
        TDD_CASE_END();
        return;
    }
    rootComponentMock_.RenderComponent(*component);
    UIView *rootView = component->GetComponentRootView();
    VideoView *videoView = reinterpret_cast<VideoView *>(rootView);
    // strong assert: loop/autoplay flags landed in the view
    bool flagsOk = (rootView != nullptr) && videoView->GetLoopFlag() && videoView->GetAutoPlayFlag();
    if (flagsOk) {
        printf("[Test Case] [VideoComponentTest003] PASSED\n");
    } else {
        printf("[Test Case] [VideoComponentTest003] FAILED\n");
    }
    /**
     * @tc.expected: step1. loop and autoplay are stored in the view flags.
     */
    EXPECT_NE(nullptr, rootView);
    if (rootView != nullptr) {
        EXPECT_EQ(true, videoView->GetLoopFlag());
        EXPECT_EQ(true, videoView->GetAutoPlayFlag());
    }
    ReleaseComponent(component);
    TDD_CASE_END();
}

/**
 * @tc.name: Component_Video_Attr_Test_004
 * @tc.desc: Verify muted attribute dispatch keeps the component alive.
 */
void VideoComponentTddTest::VideoComponentTest004()
{
    TDD_CASE_BEGIN();
    /**
     * @tc.steps: step1. create video component with muted=true.
     */
    SetStrAttr(objAttrs, "src", VIDEO_SRC);
    SetBoolAttr(objAttrs, "muted", true);

    Component *component = CreateVideoComponent(objGlob);
    if (component == nullptr) {
        printf("[Test Case] [VideoComponentTest004] FAILED: component is null\n");
        EXPECT_NE(nullptr, component);
        TDD_CASE_END();
        return;
    }
    rootComponentMock_.RenderComponent(*component);
    UIView *rootView = component->GetComponentRootView();
    VideoView *videoView = reinterpret_cast<VideoView *>(rootView);
    // strong assert: muted flag landed in the view
    bool mutedOk = (rootView != nullptr) && videoView->GetMuted();
    if (mutedOk) {
        printf("[Test Case] [VideoComponentTest004] PASSED\n");
    } else {
        printf("[Test Case] [VideoComponentTest004] FAILED\n");
    }
    /**
     * @tc.expected: step1. muted=true is stored in the view.
     */
    EXPECT_NE(nullptr, rootView);
    if (rootView != nullptr) {
        EXPECT_EQ(true, videoView->GetMuted());
    }
    ReleaseComponent(component);
    TDD_CASE_END();
}

/**
 * @tc.name: Component_Video_Attr_Test_005
 * @tc.desc: Verify poster attribute dispatch keeps the component alive.
 */
void VideoComponentTddTest::VideoComponentTest005()
{
    TDD_CASE_BEGIN();
    /**
     * @tc.steps: step1. create video component with poster path.
     */
    SetStrAttr(objAttrs, "src", VIDEO_SRC);
    SetStrAttr(objAttrs, "poster", "/common/images/video.png");

    Component *component = CreateVideoComponent(objGlob);
    if (component == nullptr) {
        printf("[Test Case] [VideoComponentTest005] FAILED: component is null\n");
        EXPECT_NE(nullptr, component);
        TDD_CASE_END();
        return;
    }
    rootComponentMock_.RenderComponent(*component);
    UIView *rootView = component->GetComponentRootView();
    VideoView *videoView = reinterpret_cast<VideoView *>(rootView);
    // strong assert: poster path landed in the view
    bool posterOk = (rootView != nullptr) && (videoView->GetPosterSrc() != nullptr) &&
                    (strcmp(videoView->GetPosterSrc(), "/common/images/video.png") == 0);
    if (posterOk) {
        printf("[Test Case] [VideoComponentTest005] PASSED\n");
    } else {
        printf("[Test Case] [VideoComponentTest005] FAILED\n");
    }
    /**
     * @tc.expected: step1. the poster path is stored unchanged.
     */
    EXPECT_NE(nullptr, rootView);
    if (rootView != nullptr) {
        EXPECT_EQ(0, strcmp(videoView->GetPosterSrc(), "/common/images/video.png"));
    }
    ReleaseComponent(component);
    TDD_CASE_END();
}

/**
 * @tc.name: Component_Video_Event_Test_006
 * @tc.desc: Verify the private event set (prepared/start/pause/finish/timeupdate)
 *           can be registered and released without crashing
 *           (guards ParseEvents -> RegisterPrivateEventListener wiring).
 */
void VideoComponentTddTest::VideoComponentTest006()
{
    TDD_CASE_BEGIN();
    /**
     * @tc.steps: step1. create video component with all private events bound.
     */
    SetStrAttr(objAttrs, "src", VIDEO_SRC);
    const char * const eventNames[] = { "prepared", "start", "pause", "finish", "timeupdate" };
    jerry_value_t onObj = BindPrivateEvents(objGlob, eventNames, sizeof(eventNames) / sizeof(eventNames[0]));

    Component *component = CreateVideoComponent(objGlob);
    if (component == nullptr) {
        printf("[Test Case] [VideoComponentTest006] FAILED: component is null\n");
        UnbindPrivateEvents(objGlob, onObj);
        EXPECT_NE(nullptr, component);
        TDD_CASE_END();
        return;
    }
    rootComponentMock_.RenderComponent(*component);
    UIView *rootView = component->GetComponentRootView();
    ReleaseComponent(component);
    UnbindPrivateEvents(objGlob, onObj);
    if (rootView != nullptr) {
        printf("[Test Case] [VideoComponentTest006] PASSED\n");
    } else {
        printf("[Test Case] [VideoComponentTest006] FAILED\n");
    }
    /**
     * @tc.expected: step1. events register and the component releases cleanly.
     */
    EXPECT_NE(nullptr, rootView);
    TDD_CASE_END();
}

/**
 * @tc.name: Component_Video_Style_Test_007
 * @tc.desc: Verify staticStyle width/height is applied to the root view.
 */
void VideoComponentTddTest::VideoComponentTest007()
{
    TDD_CASE_BEGIN();
    /**
     * @tc.steps: step1. create video component with 960x480 static style.
     */
    SetStrAttr(objAttrs, "src", VIDEO_SRC);
    SetNumStyle(objStaticStyle, "width", TEST_ROOT_WIDTH);
    SetNumStyle(objStaticStyle, "height", TEST_ROOT_HEIGHT);

    Component *component = CreateVideoComponent(objGlob);
    if (component == nullptr) {
        printf("[Test Case] [VideoComponentTest007] FAILED: component is null\n");
        EXPECT_NE(nullptr, component);
        TDD_CASE_END();
        return;
    }
    rootComponentMock_.RenderComponent(*component);

    UIView *rootView = component->GetComponentRootView();
    bool sizeOk = (rootView != nullptr) && (rootView->GetWidth() == TEST_ROOT_WIDTH) &&
                  (rootView->GetHeight() == TEST_ROOT_HEIGHT);
    if (sizeOk) {
        printf("[Test Case] [VideoComponentTest007] PASSED\n");
    } else {
        printf("[Test Case] [VideoComponentTest007] FAILED\n");
    }
    /**
     * @tc.expected: step1. root view is 960x480.
     */
    EXPECT_NE(nullptr, rootView);
    if (rootView != nullptr) {
        EXPECT_EQ(TEST_ROOT_WIDTH, rootView->GetWidth());
        EXPECT_EQ(TEST_ROOT_HEIGHT, rootView->GetHeight());
    }
    ReleaseComponent(component);
    TDD_CASE_END();
}

/**
 * @tc.name: Component_Video_View_Test_008
 * @tc.desc: Verify the floating panel geometry: the surface spans the full view
 *           and the panel overlays the bottom strip (regression guard for the
 *           SetSurfaceView dimension swap bug where a fullscreen 960x480 UI
 *           collapsed into a 480x480 region).
 */
void VideoComponentTddTest::VideoComponentTest008()
{
    TDD_CASE_BEGIN();
    /**
     * @tc.steps: step1. create a VideoView, resize to fullscreen UI and layout it.
     */
    VideoView *videoView = new VideoView();
    if (videoView == nullptr) {
        printf("[Test Case] [VideoComponentTest008] FAILED: view is null\n");
        EXPECT_NE(nullptr, videoView);
        TDD_CASE_END();
        return;
    }
    if (!videoView->CreateVideoView()) {
        printf("[Test Case] [VideoComponentTest008] FAILED: CreateVideoView failed\n");
        delete videoView;
        EXPECT_EQ(true, false);
        TDD_CASE_END();
        return;
    }
    videoView->Resize(TEST_ROOT_WIDTH, TEST_ROOT_HEIGHT);
    videoView->SetVideoView();

    // children order fixed in CreateVideoView: surface -> poster -> panel
    UIView *surfaceChild = videoView->GetChildrenHead();
    UIView *panelChild = (surfaceChild != nullptr) ? surfaceChild->GetNextSibling() : nullptr;
    panelChild = (panelChild != nullptr) ? panelChild->GetNextSibling() : nullptr;
    int16_t panelHeight = static_cast<int16_t>(PanelView::DEFAULT_PANEL_HEIGHT);
    bool geomOk = (surfaceChild != nullptr) && (surfaceChild->GetWidth() == TEST_ROOT_WIDTH) &&
                  (surfaceChild->GetHeight() == TEST_ROOT_HEIGHT);
    geomOk = geomOk && (panelChild != nullptr) && (panelChild->GetWidth() == TEST_ROOT_WIDTH) &&
             (panelChild->GetHeight() == panelHeight) &&
             (panelChild->GetOrigRect().GetY() == (TEST_ROOT_HEIGHT - panelHeight));
    if (geomOk) {
        printf("[Test Case] [VideoComponentTest008] PASSED\n");
    } else {
        printf("[Test Case] [VideoComponentTest008] FAILED\n");
    }
    /**
     * @tc.expected: step1. surface is 960x480 (full), the panel overlays the
     *               bottom: 960 x panelHeight at y = 480 - panelHeight.
     */
    EXPECT_NE(nullptr, surfaceChild);
    if (surfaceChild != nullptr) {
        EXPECT_EQ(TEST_ROOT_WIDTH, surfaceChild->GetWidth());
        EXPECT_EQ(TEST_ROOT_HEIGHT, surfaceChild->GetHeight());
    }
    EXPECT_NE(nullptr, panelChild);
    if (panelChild != nullptr) {
        EXPECT_EQ(TEST_ROOT_WIDTH, panelChild->GetWidth());
        EXPECT_EQ(panelHeight, panelChild->GetHeight());
        EXPECT_EQ(TEST_ROOT_HEIGHT - panelHeight, panelChild->GetOrigRect().GetY());
    }
    delete videoView;
    TDD_CASE_END();
}

/**
 * @tc.name: Component_Video_Attr_Test_009
 * @tc.desc: Verify the full video001-style option set (src + controls + loop + muted +
 *           poster + all private events) renders and releases without crashing.
 */
void VideoComponentTddTest::VideoComponentTest009()
{
    TDD_CASE_BEGIN();
    /**
     * @tc.steps: step1. create video component with the full option set.
     */
    SetStrAttr(objAttrs, "src", VIDEO_SRC);
    SetBoolAttr(objAttrs, "controls", true);
    SetBoolAttr(objAttrs, "loop", true);
    SetBoolAttr(objAttrs, "muted", false);
    SetStrAttr(objAttrs, "poster", "/common/images/video.png");
    SetNumStyle(objStaticStyle, "width", TEST_ROOT_WIDTH);
    SetNumStyle(objStaticStyle, "height", TEST_ROOT_HEIGHT);
    const char * const eventNames[] = { "prepared", "start", "pause", "finish", "timeupdate" };
    jerry_value_t onObj = BindPrivateEvents(objGlob, eventNames, sizeof(eventNames) / sizeof(eventNames[0]));

    Component *component = CreateVideoComponent(objGlob);
    if (component == nullptr) {
        printf("[Test Case] [VideoComponentTest009] FAILED: component is null\n");
        UnbindPrivateEvents(objGlob, onObj);
        EXPECT_NE(nullptr, component);
        TDD_CASE_END();
        return;
    }
    rootComponentMock_.RenderComponent(*component);
    UIView *rootView = component->GetComponentRootView();
    ReleaseComponent(component);
    UnbindPrivateEvents(objGlob, onObj);
    if (rootView != nullptr) {
        printf("[Test Case] [VideoComponentTest009] PASSED\n");
    } else {
        printf("[Test Case] [VideoComponentTest009] FAILED\n");
    }
    /**
     * @tc.expected: step1. the combined option set renders and releases cleanly.
     */
    EXPECT_NE(nullptr, rootView);
    TDD_CASE_END();
}

/**
 * @tc.name: Component_Video_Ref_Test_012
 * @tc.desc: Timeupdate refcount storm — reproduce the on-board "JS REF LIMIT"
 *           abort. The progress pump fires the timeupdate chain 4 times per
 *           second, and ECMA_OBJECT_MAX_REF is 1022, so a single unbalanced
 *           acquire kills a long-playing app in ~4 minutes. This case hammers
 *           the exact dispatch chain far beyond the limit: any unbalanced
 *           acquire aborts the door binary here, and the last printed phase
 *           marker identifies the guilty stage.
 */
void VideoComponentTddTest::VideoComponentTest012()
{
    TDD_CASE_BEGIN();
    /**
     * @tc.steps: step1. register the timeupdate handler through the production
     *            path (on object -> ParseEvents -> RegisterPrivateEventListener)
     *            and render, then fetch the handle the pump would call.
     */
    SetStrAttr(objAttrs, "src", VIDEO_SRC);
    const char * const eventNames[] = { "prepared", "start", "pause", "finish", "timeupdate" };
    jerry_value_t onObj = BindPrivateEvents(objGlob, eventNames, sizeof(eventNames) / sizeof(eventNames[0]));

    Component *component = CreateVideoComponent(objGlob);
    if (component == nullptr) {
        printf("[Test Case] [VideoComponentTest012] FAILED: component is null\n");
        UnbindPrivateEvents(objGlob, onObj);
        EXPECT_NE(nullptr, component);
        TDD_CASE_END();
        return;
    }
    rootComponentMock_.RenderComponent(*component);
    // no pointer adjustment is performed: safe only because FlexLayout
    // (the UIView branch) is VideoView's first base, see video_view.h
    VideoView *videoView = reinterpret_cast<VideoView *>(component->GetComponentRootView());
    jerry_value_t handler = (videoView != nullptr) ? videoView->GetTimeUpdateSyncCBFunc() : UNDEFINED;
    bool stormReady = (videoView != nullptr) && jerry_value_is_function(handler);
    if (!stormReady) {
        printf("[Test Case] [VideoComponentTest012] FAILED: timeupdate handler not registered\n");
    }
    /**
     * @tc.steps: step2. phase B — hammer the root-lookup helper used inside
     *            every beat, isolating the global+viewModel acquire/release
     *            pair of CallJSFunctionOnRoot.
     */
    const int32_t stormRounds = 3000; // far beyond 1023 (ECMA_OBJECT_MAX_REF)
    if (stormReady) {
        printf("[Test Case] [VideoComponentTest012] phase B start: %d rounds\n", stormRounds);
        jerry_value_t args[1];
        args[0] = jerry_create_number(0);
        for (int32_t i = 0; i < stormRounds; i++) {
            jerry_release_value(CallJSFunctionOnRoot(handler, args, 1));
        }
        jerry_release_value(args[0]);
        printf("[Test Case] [VideoComponentTest012] phase B survived\n");
        /**
         * @tc.steps: step3. phase A — hammer the full per-beat chain
         *            (CallJSFunctionWithOnePara: fresh object + currenttime/time
         *            properties + root lookup + JS call), exactly what the
         *            pump executes every 250ms.
         */
        printf("[Test Case] [VideoComponentTest012] phase A start: %d rounds\n", stormRounds);
        for (int32_t i = 0; i < stormRounds; i++) {
            videoView->CallJSFunctionWithOnePara(handler, i);
        }
        printf("[Test Case] [VideoComponentTest012] phase A survived\n");
    }
    ReleaseComponent(component);
    UnbindPrivateEvents(objGlob, onObj);
    if (stormReady) {
        printf("[Test Case] [VideoComponentTest012] PASSED\n");
    }
    /**
     * @tc.expected: step1. surviving both storms proves every acquire in the
     *               pump's jerry tail is paired with a release; if this case
     *               still aborts with REF LIMIT, the last phase marker printed
     *               on the console names the leaking stage.
     */
    EXPECT_EQ(true, stormReady);
    TDD_CASE_END();
}

/**
 * @tc.name: Component_Video_Ref_Test_013
 * @tc.desc: Finish/error handler context regression and exception storm.
 *           ace-loader binds page handlers as bare references (_vm.onXxx),
 *           so the callee context decides "this". The old UNDEFINED context
 *           made every strict-mode finish handler throw a TypeError (no
 *           finish-driven page logic ever ran on board); CallJSFunctionOnRoot
 *           must bind the page viewModel instead. Then hammer the exception
 *           pipeline (CallJSFunction -> PrintErrorMessage -> DfxAssist) far
 *           beyond ECMA_OBJECT_MAX_REF: any unbalanced acquire in the error
 *           dump path aborts the door binary with "JS REF LIMIT".
 */
void VideoComponentTddTest::VideoComponentTest013()
{
    TDD_CASE_BEGIN();
    /**
     * @tc.steps: step1. plant global.$root as the fake page viewModel with a
     *            numeric statusLabel, and eval a strict-mode finish-like
     *            handler that writes this.statusLabel.
     */
    jerry_value_t rootObj = PlantFakeRoot(objGlob);
    jerry_value_t keyStatus = jerry_create_string(reinterpret_cast<const jerry_char_t *>("statusLabel"));
    jerry_value_t initVal = jerry_create_number(0);
    jerry_set_property(rootObj, keyStatus, initVal);
    jerry_release_value(initVal);

    const char * const finisherSrc = "'use strict'; (function onFinish(){ this.statusLabel = 42; })";
    jerry_value_t finisher = EvalSnippet(finisherSrc);
    bool contextFixed = false;
    if (jerry_value_is_function(finisher)) {
        /**
         * @tc.steps: step2. negative control first: the historical UNDEFINED
         *            context must throw (documents the bug), then the fixed
         *            OnRoot path must run the handler and land this.statusLabel.
         */
        contextFixed = RootContextFixed(finisher, rootObj);
    }
    /**
     * @tc.steps: step3. exception storm A (historical repro): hammer the OLD
     *            call shape — strict handler writing this.xxx with UNDEFINED
     *            context throws on every round, exactly like the broken
     *            finish era on board.
     */
    const int32_t stormRounds = 1200; // beyond 1023 (ECMA_OBJECT_MAX_REF)
    if (contextFixed) {
        printf("[Test Case] [VideoComponentTest013] storm A start: %d rounds\n", stormRounds);
        RunExceptionStorm(finisher, UNDEFINED, stormRounds);
        printf("[Test Case] [VideoComponentTest013] storm A survived\n");
        /**
         * @tc.steps: step4. exception storm B (pipeline robustness): hammer
         *                    the FIXED OnRoot path with a handler that throws
         *                    regardless of the context (ReferenceError), so
         *                    the full error dump pipeline runs per round.
         */
        const char * const throwerSrc = "(function alwaysThrows(){ nosuchvariable; })";
        jerry_value_t thrower = EvalSnippet(throwerSrc);
        if (jerry_value_is_function(thrower)) {
            printf("[Test Case] [VideoComponentTest013] storm B start: %d rounds\n", stormRounds);
            RunOnRootExceptionStorm(thrower, stormRounds);
            printf("[Test Case] [VideoComponentTest013] storm B survived\n");
        } else {
            contextFixed = false;
        }
        jerry_release_value(thrower);
    }
    jerry_release_value(finisher);
    jerry_release_value(keyStatus);
    ReleaseFakeRoot(objGlob, rootObj);
    if (contextFixed) {
        printf("[Test Case] [VideoComponentTest013] PASSED\n");
    } else {
        printf("[Test Case] [VideoComponentTest013] FAILED\n");
    }
    /**
     * @tc.expected: step2. OnRoot binds the viewModel as "this" and the
     *               finish handler's write lands; surviving both storms proves
     *               the exception pipeline keeps every acquire balanced.
     */
    EXPECT_EQ(true, contextFixed);
    TDD_CASE_END();
}

/**
 * @tc.name: Component_Video_Ref_Test_014
 * @tc.desc: Src-swap crash-path refcount storm. The on-board REF LIMIT abort
 *           (2026-11-17) fired at the "next" button click: finish at 00:05:30.8 ->
 *           click -> watcher src swap -> UI thread blocked ~2.5s inside
 *           UpdateView(K_SRC)->PostUpdate (rebuild wait) -> queued pump tasks
 *           + the 500ms startPlayback timer drain in a burst -> abort at
 *           00:05:34.1. 012 cleared the pump tail and 013 cleared the event
 *           context; this case hammers the remaining jerry-touching pieces
 *           of the click chain far beyond ECMA_OBJECT_MAX_REF (1022):
 *           phase A = the src-swap watcher tail exactly as the JS Observer
 *           invokes it (WatcherCallbackFunc external function with a real
 *           {el, attr} options object and fresh value strings), phase B =
 *           the $refs method bridge (element.start() and element.getDuration()
 *           through JSObject::Call, the timer's startPlayback path).
 */
void VideoComponentTddTest::VideoComponentTest014()
{
    TDD_CASE_BEGIN();
    /**
     * @tc.steps: step1. plant global.$root like the real page, bind the
     *            private event set and render the component.
     */
    jerry_value_t rootObj = PlantFakeRoot(objGlob);

    SetStrAttr(objAttrs, "src", VIDEO_SRC);
    const char * const eventNames[] = { "prepared", "start", "pause", "finish", "timeupdate" };
    jerry_value_t onObj = BindPrivateEvents(objGlob, eventNames, sizeof(eventNames) / sizeof(eventNames[0]));

    Component *component = CreateVideoComponent(objGlob);
    if (component == nullptr) {
        printf("[Test Case] [VideoComponentTest014] FAILED: component is null\n");
        UnbindPrivateEvents(objGlob, onObj);
        ReleaseFakeRoot(objGlob, rootObj);
        EXPECT_NE(nullptr, component);
        TDD_CASE_END();
        return;
    }
    rootComponentMock_.RenderComponent(*component);
    jerry_value_t element = component->GetNativeElement();

    const int32_t stormRounds = 1200; // beyond 1023 (ECMA_OBJECT_MAX_REF)
    /**
     * @tc.steps: step2. phase A — hammer the src-swap watcher tail: build the
     *            real options object ({el: nativeElement, attr: "src"}) and
     *            call WatcherCallbackFunc as an external function with a
     *            fresh value string per round, exactly the native chain the
     *            JS Observer runs for this.videoSrc = <new src> (UpdateView
     *            -> SetVideoSource -> PostUpdate/rebuild included).
     */
    jerry_value_t options = jerry_create_object();
    JerrySetNamedProperty(options, ARG_WATCH_EL, element);
    jerry_value_t attrKey = jerry_create_string(reinterpret_cast<const jerry_char_t *>("src"));
    JerrySetNamedProperty(options, ARG_WATCH_ATTR, attrKey);
    jerry_value_t lastValue = jerry_create_string(reinterpret_cast<const jerry_char_t *>(VIDEO_SRC));
    jerry_value_t watcherFn = jerry_create_external_function(WatcherCallbackFunc);
    bool phaseARan = jerry_value_is_function(watcherFn);
    if (phaseARan) {
        printf("[Test Case] [VideoComponentTest014] phase A start: %d rounds\n", stormRounds);
        RunSrcSwapWatcherStorm(watcherFn, options, lastValue, stormRounds);
        printf("[Test Case] [VideoComponentTest014] phase A survived\n");
    }
    /**
     * @tc.steps: step3. phase B — hammer the $refs method bridge the 500ms
     *            timer drives: element.start() (startPlayback path, fails
     *            harmlessly without a prepared player) and
     *            element.getDuration() (prepared fallback path).
     */
    if (phaseARan) {
        printf("[Test Case] [VideoComponentTest014] phase B start: %d rounds\n", stormRounds);
        RunMethodBridgeStorm(element, "start", stormRounds);
        printf("[Test Case] [VideoComponentTest014] phase B start survived\n");
        RunMethodBridgeStorm(element, "getDuration", stormRounds);
        printf("[Test Case] [VideoComponentTest014] phase B survived\n");
    }
    ReleaseJerryValue(watcherFn, lastValue, attrKey, options, VA_ARG_END_FLAG);
    ReleaseComponent(component);
    UnbindPrivateEvents(objGlob, onObj);
    ReleaseFakeRoot(objGlob, rootObj);
    if (phaseARan) {
        printf("[Test Case] [VideoComponentTest014] PASSED\n");
    }
    /**
     * @tc.expected: step2/3. surviving both storms proves every acquire in
     *               the click chain is paired with a release; if this case
     *               still aborts with "JS REF LIMIT", the last printed phase
     *               marker names the leaking stage.
     */
    EXPECT_EQ(true, phaseARan);
    TDD_CASE_END();
}

void VideoComponentTddTest::RunTests()
{
    VideoComponentTddTest::VideoComponentTest001();
    VideoComponentTddTest::VideoComponentTest002();
    VideoComponentTddTest::VideoComponentTest003();
    VideoComponentTddTest::VideoComponentTest004();
    VideoComponentTddTest::VideoComponentTest005();
    VideoComponentTddTest::VideoComponentTest006();
    VideoComponentTddTest::VideoComponentTest007();
    VideoComponentTddTest::VideoComponentTest008();
    VideoComponentTddTest::VideoComponentTest009();
    VideoComponentTddTest::VideoComponentTest012();
    VideoComponentTddTest::VideoComponentTest013();
    VideoComponentTddTest::VideoComponentTest014();
}

#ifdef TDD_ASSERTIONS
/**
 * @tc.name: Component_Video_Attr_Test_001
 * @tc.desc: Verify the video component can be created with only the src attribute.
 */
HWTEST_F(VideoComponentTddTest, video001, TestSize.Level0)
{
    VideoComponentTddTest::VideoComponentTest001();
}

/**
 * @tc.name: Component_Video_Attr_Test_002
 * @tc.desc: Verify controls=false hides the native control panel.
 */
HWTEST_F(VideoComponentTddTest, video002, TestSize.Level0)
{
    VideoComponentTddTest::VideoComponentTest002();
}

/**
 * @tc.name: Component_Video_Attr_Test_003
 * @tc.desc: Verify loop/autoplay attribute dispatch keeps the component alive.
 */
HWTEST_F(VideoComponentTddTest, video003, TestSize.Level1)
{
    VideoComponentTddTest::VideoComponentTest003();
}

/**
 * @tc.name: Component_Video_Attr_Test_004
 * @tc.desc: Verify muted attribute dispatch keeps the component alive.
 */
HWTEST_F(VideoComponentTddTest, video004, TestSize.Level1)
{
    VideoComponentTddTest::VideoComponentTest004();
}

/**
 * @tc.name: Component_Video_Attr_Test_005
 * @tc.desc: Verify poster attribute dispatch keeps the component alive.
 */
HWTEST_F(VideoComponentTddTest, video005, TestSize.Level1)
{
    VideoComponentTddTest::VideoComponentTest005();
}

/**
 * @tc.name: Component_Video_Event_Test_006
 * @tc.desc: Verify the private event set registers and releases without crashing.
 */
HWTEST_F(VideoComponentTddTest, video006, TestSize.Level0)
{
    VideoComponentTddTest::VideoComponentTest006();
}

/**
 * @tc.name: Component_Video_Style_Test_007
 * @tc.desc: Verify staticStyle width/height is applied to the root view.
 */
HWTEST_F(VideoComponentTddTest, video007, TestSize.Level1)
{
    VideoComponentTddTest::VideoComponentTest007();
}

/**
 * @tc.name: Component_Video_View_Test_008
 * @tc.desc: Verify VideoView surface geometry (dimension-swap regression guard).
 */
HWTEST_F(VideoComponentTddTest, video008, TestSize.Level0)
{
    VideoComponentTddTest::VideoComponentTest008();
}

/**
 * @tc.name: Component_Video_Attr_Test_009
 * @tc.desc: Verify the full video001-style option set renders and releases cleanly.
 */
HWTEST_F(VideoComponentTddTest, video009, TestSize.Level0)
{
    VideoComponentTddTest::VideoComponentTest009();
}

/**
 * @tc.name: Component_Video_Ref_Test_012
 * @tc.desc: Timeupdate refcount storm: surviving 2x3000 hammer rounds proves
 *           every acquire in the pump's jerry tail is paired with a release.
 */
HWTEST_F(VideoComponentTddTest, video012, TestSize.Level1)
{
    VideoComponentTddTest::VideoComponentTest012();
}

/**
 * @tc.name: Component_Video_Ref_Test_013
 * @tc.desc: Finish/error context regression (OnRoot binds the viewModel as
 *           "this") + exception pipeline storm beyond ECMA_OBJECT_MAX_REF.
 */
HWTEST_F(VideoComponentTddTest, video013, TestSize.Level1)
{
    VideoComponentTddTest::VideoComponentTest013();
}

/**
 * @tc.name: Component_Video_Ref_Test_014
 * @tc.desc: Src-swap crash-path storm: surviving 1200 watcher-tail rounds and
 *           2x1200 $refs method-bridge rounds proves every acquire in the
 *           click chain (src swap + startPlayback timer path) is balanced.
 */
HWTEST_F(VideoComponentTddTest, video014, TestSize.Level1)
{
    VideoComponentTddTest::VideoComponentTest014();
}
#endif
} // namespace ACELite
} // namespace OHOS

#endif // FEATURE_COMPONENT_VIDEO
