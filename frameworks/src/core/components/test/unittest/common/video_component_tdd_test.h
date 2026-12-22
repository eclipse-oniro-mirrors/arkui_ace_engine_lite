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

#ifndef OHOS_ACELITE_TEST_VIDEO_COMPONENT_H
#define OHOS_ACELITE_TEST_VIDEO_COMPONENT_H

#include "component_factory.h"
#include "root_component_mock.h"
#include "test_common.h"

#ifdef TDD_ASSERTIONS
#include <climits>
#include <gtest/gtest.h>
#else
#include <typeinfo.h>
#endif

#if (FEATURE_COMPONENT_VIDEO == 1)
namespace OHOS {
namespace ACELite {
#ifdef TDD_ASSERTIONS
using namespace std;
using namespace testing::ext;
class VideoComponentTddTest : public testing::Test {
#else
class VideoComponentTddTest {
#endif
public:
    VideoComponentTddTest();
    ~VideoComponentTddTest() {}
    void SetUp();
    void TearDown();
    // creation smoke: src only, root view + panel exist
    void VideoComponentTest001();
    // controls=false hides the native panel
    void VideoComponentTest002();
    // loop/autoplay attribute dispatch keeps the component alive
    void VideoComponentTest003();
    // muted attribute dispatch keeps the component alive
    void VideoComponentTest004();
    // poster attribute dispatch keeps the component alive
    void VideoComponentTest005();
    // private events (prepared/start/pause/finish/timeupdate) register and release
    void VideoComponentTest006();
    // staticStyle width/height is applied to the root view
    void VideoComponentTest007();
    // VideoView surface geometry: fullscreen UI maps to full surface, panel height subtracted
    void VideoComponentTest008();
    // full attribute+event option set combined (video001 style smoke)
    void VideoComponentTest009();
    // timeupdate refcount storm: hammer the pump's jerry tail far beyond
    // ECMA_OBJECT_MAX_REF (1022) — aborts with "JS REF LIMIT" if any acquire
    // in the dispatch chain is unbalanced (on-board crash repro)
    void VideoComponentTest012();
    // finish/error handler context regression + exception storm: OnRoot must
    // bind the page viewModel as "this" (the old UNDEFINED context made every
    // translated strict-mode finish handler throw), and the native exception
    // pipeline (CallJSFunction -> PrintErrorMessage -> DfxAssist) must survive
    // a storm far beyond ECMA_OBJECT_MAX_REF
    void VideoComponentTest013();
    // src-swap crash-path storm: the on-board crash (2026-11-17) fired at the
    // "next" button click — JS setter -> WatcherCallbackFunc -> UpdateView(K_SRC) ->
    // PostUpdate (rebuild wait), then the 500ms timer's $refs method bridge
    // (start/getDuration). 012 cleared the pump tail, 013 cleared the event
    // context; this case hammers the remaining jerry-touching pieces of the
    // click chain far beyond ECMA_OBJECT_MAX_REF (1022)
    void VideoComponentTest014();
    void RunTests();

    jerry_value_t objGlob;
    jerry_value_t objAttrs;
    jerry_value_t objStaticStyle;

private:
    RootComponentMock rootComponentMock_;
};
} // namespace ACELite
} // namespace OHOS

#endif // FEATURE_COMPONENT_VIDEO
#endif // OHOS_ACELITE_TEST_VIDEO_COMPONENT_H
