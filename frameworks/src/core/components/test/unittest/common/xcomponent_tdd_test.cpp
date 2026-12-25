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

#include "xcomponent_tdd_test.h"
#include "acelite_config.h"
#include "base_test.h"
#include "js_fwk_common.h"
#include "ui_xcomponent_view.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {
constexpr int32_t XCOMPONENT_TEST_WIDTH = 240;
constexpr int32_t XCOMPONENT_TEST_HEIGHT = 240;
constexpr int SURFACE_ID_STRING_RADIX = 10; /* surface id is a decimal string */
constexpr size_t SURFACE_ID_BUF_LEN = 32;

bool g_onloadFired = false;
bool g_ondestroyFired = false;

jerry_value_t TestOnloadHandler(const jerry_value_t functionObj, const jerry_value_t thisVal,
                                const jerry_value_t args[], const jerry_length_t argsNum)
{
    (void)functionObj;
    (void)thisVal;
    (void)args;
    (void)argsNum;
    g_onloadFired = true;
    return jerry_create_undefined();
}

jerry_value_t TestOnDestroyHandler(const jerry_value_t functionObj, const jerry_value_t thisVal,
                                   const jerry_value_t args[], const jerry_length_t argsNum)
{
    (void)functionObj;
    (void)thisVal;
    (void)args;
    (void)argsNum;
    g_ondestroyFired = true;
    return jerry_create_undefined();
}
} // namespace

namespace OHOS {
namespace ACELite {
#if (FEATURE_COMPONENT_XCOMPONENT == 1)

/*
 * Calls the component's named function "getXComponentSurfaceId" (the JS-side
 * API) and parses the returned string into a surface id. Returns 0 when the
 * API returns an empty string or a non-numeric value.
 */
uint64_t GetApiSurfaceId(Component *component)
{
    if (component == nullptr) {
        return 0;
    }
    jerry_value_t element = component->GetNativeElement();
    jerry_value_t func = jerryx_get_property_str(element, "getXComponentSurfaceId");
    if (jerry_value_is_undefined(func)) {
        jerry_release_value(func);
        return 0;
    }
    jerry_value_t sidValue = jerry_call_function(func, element, nullptr, 0);
    jerry_release_value(func);
    uint64_t id = 0;
    if (!jerry_value_is_string(sidValue)) {
        jerry_release_value(sidValue);
        return 0;
    }
    char buf[SURFACE_ID_BUF_LEN] = { 0 };
    jerry_size_t len = jerry_string_to_char_buffer(sidValue, reinterpret_cast<jerry_char_t *>(buf),
                                                   sizeof(buf) - 1);
    jerry_release_value(sidValue);
    if (len > 0) {
        id = strtoull(buf, nullptr, SURFACE_ID_STRING_RADIX);
    }
    return id;
}


XComponentTddTest::XComponentTddTest() : BaseTest()
{
    componentNameId_ = KeyParser::ParseKeyId("xcomponent", strlen("xcomponent"));
}

void XComponentTddTest::ComponentXComponentCreateTest001()
{
    TDD_CASE_BEGIN();
    /* *
     * @tc.steps: step1. create xcomponent with type="surface".
     */
    JerrySetStringProperty(attrsObj_, "type", "surface");
    Component *component = GetRenderedComponent(componentNameId_);
    EXPECT_NE(nullptr, component);
    if (component != nullptr) {
        UIXComponentView *view = reinterpret_cast<UIXComponentView *>(component->GetComponentRootView());
        /* *
         * @tc.expected: step2. root view is a ready UIXComponentView with a valid surface id.
         */
        EXPECT_NE(nullptr, view);
        if (view != nullptr) {
            EXPECT_TRUE(view->IsReady());
            EXPECT_TRUE(view->GetSurfaceId() != 0);
        }
        ReleaseComponent(component);
        component = nullptr;
    }
    TDD_CASE_END();
}

void XComponentTddTest::ComponentXComponentGeometryTest002()
{
    TDD_CASE_BEGIN();
    JerrySetStringProperty(attrsObj_, "type", "surface");
    JerrySetNumberProperty(styleObj_, "width", XCOMPONENT_TEST_WIDTH);
    JerrySetNumberProperty(styleObj_, "height", XCOMPONENT_TEST_HEIGHT);
    Component *component = GetRenderedComponent(componentNameId_);
    EXPECT_NE(nullptr, component);
    if (component != nullptr) {
        UIXComponentView *view = reinterpret_cast<UIXComponentView *>(component->GetComponentRootView());
        /* *
         * @tc.expected: step2. the staticStyle size is applied to the native view.
         */
        EXPECT_NE(nullptr, view);
        if (view != nullptr) {
            EXPECT_EQ(XCOMPONENT_TEST_WIDTH, view->GetWidth());
            EXPECT_EQ(XCOMPONENT_TEST_HEIGHT, view->GetHeight());
        }
        ReleaseComponent(component);
        component = nullptr;
    }
    TDD_CASE_END();
}

void XComponentTddTest::ComponentXComponentTypeRejectTest003()
{
    TDD_CASE_BEGIN();
    /* *
     * @tc.steps: step1. create xcomponent, then update type with valid and
     * invalid values through the public attribute path.
     */
    JerrySetStringProperty(attrsObj_, "type", "surface");
    Component *component = GetRenderedComponent(componentNameId_);
    EXPECT_NE(nullptr, component);
    if (component == nullptr) {
        TDD_CASE_END();
        return;
    }

    jerry_value_t surfaceVal = jerry_create_string(reinterpret_cast<const jerry_char_t *>("surface"));
    /* *
     * @tc.expected: step2. type=surface is accepted.
     */
    EXPECT_TRUE(component->UpdateView(K_TYPE, surfaceVal));
    jerry_release_value(surfaceVal);

    jerry_value_t videoVal = jerry_create_string(reinterpret_cast<const jerry_char_t *>("video"));
    /* *
     * @tc.expected: step3. type other than surface is rejected.
     */
    EXPECT_FALSE(component->UpdateView(K_TYPE, videoVal));
    jerry_release_value(videoVal);

    const char embeddedNul[] = { 's', 'u', 'r', 'f', 'a', 'c', 'e', '\0', 'x' };
    jerry_value_t nulVal = jerry_create_string_sz_from_utf8(reinterpret_cast<const jerry_char_t *>(embeddedNul),
                                                            sizeof(embeddedNul));
    /* *
     * @tc.expected: step4. "surface\0xxx" with an embedded NUL is rejected by
     * the exact length check.
     */
    EXPECT_FALSE(component->UpdateView(K_TYPE, nulVal));
    jerry_release_value(nulVal);

    /* *
     * @tc.expected: step5. invalid type values must not break the native view.
     */
    UIXComponentView *view = reinterpret_cast<UIXComponentView *>(component->GetComponentRootView());
    EXPECT_NE(nullptr, view);
    if (view != nullptr) {
        EXPECT_TRUE(view->IsReady());
    }
    ReleaseComponent(component);
    component = nullptr;
    TDD_CASE_END();
}

void XComponentTddTest::ComponentXComponentMultiInstanceTest004()
{
    TDD_CASE_BEGIN();
    JerrySetStringProperty(attrsObj_, "type", "surface");
    Component *component1 = GetRenderedComponent(componentNameId_);
    Component *component2 = GetRenderedComponent(componentNameId_);
    EXPECT_NE(nullptr, component1);
    EXPECT_NE(nullptr, component2);
    if ((component1 != nullptr) && (component2 != nullptr)) {
        UIXComponentView *view1 = reinterpret_cast<UIXComponentView *>(component1->GetComponentRootView());
        UIXComponentView *view2 = reinterpret_cast<UIXComponentView *>(component2->GetComponentRootView());
        EXPECT_NE(nullptr, view1);
        EXPECT_NE(nullptr, view2);
        if ((view1 != nullptr) && (view2 != nullptr)) {
            /* *
             * @tc.expected: step2. each instance owns a distinct surface id.
             */
            EXPECT_TRUE(view1->GetSurfaceId() != view2->GetSurfaceId());
        }
    }
    if (component1 != nullptr) {
        ReleaseComponent(component1);
        component1 = nullptr;
    }
    if (component2 != nullptr) {
        ReleaseComponent(component2);
        component2 = nullptr;
    }
    TDD_CASE_END();
}

void XComponentTddTest::ComponentXComponentSurfaceIdApiTest005()
{
    TDD_CASE_BEGIN();
    /* *
     * @tc.steps: step1. create an un-rendered component: the surface is not
     * created yet, so the JS API must return an empty string.
     */
    jerry_value_t children = jerry_create_null();
    Component *component = ComponentFactory::CreateComponent(componentNameId_, globObj_, children);
    jerry_release_value(children);
    EXPECT_NE(nullptr, component);
    if (component == nullptr) {
        TDD_CASE_END();
        return;
    }
    EXPECT_EQ(static_cast<uint64_t>(0), GetApiSurfaceId(component));
    ReleaseComponent(component);

    /* *
     * @tc.steps: step2. render a component: the JS API returns the same
     * surface id as the native view holds.
     */
    JerrySetStringProperty(attrsObj_, "type", "surface");
    Component *rendered = GetRenderedComponent(componentNameId_);
    EXPECT_NE(nullptr, rendered);
    if (rendered == nullptr) {
        TDD_CASE_END();
        return;
    }
    UIXComponentView *view = reinterpret_cast<UIXComponentView *>(rendered->GetComponentRootView());
    EXPECT_NE(nullptr, view);
    if (view != nullptr) {
        uint64_t viewId = view->GetSurfaceId();
        EXPECT_TRUE(viewId != 0);
        /* *
         * @tc.expected: step3. getXComponentSurfaceId matches the view id.
         */
        EXPECT_EQ(viewId, GetApiSurfaceId(rendered));
    }
    ReleaseComponent(rendered);
    rendered = nullptr;
    TDD_CASE_END();
}

void XComponentTddTest::ComponentXComponentLifecycleTest006()
{
    TDD_CASE_BEGIN();
    /* *
     * @tc.steps: step1. register onload/ondestroy through the events object.
     */
    g_onloadFired = false;
    g_ondestroyFired = false;
    jerry_value_t eventsObj = jerry_create_object();
    jerry_value_t onloadFn = jerry_create_external_function(TestOnloadHandler);
    JerrySetNamedProperty(eventsObj, "load", onloadFn);
    jerry_release_value(onloadFn);
    jerry_value_t ondestroyFn = jerry_create_external_function(TestOnDestroyHandler);
    JerrySetNamedProperty(eventsObj, "destroy", ondestroyFn);
    jerry_release_value(ondestroyFn);
    JerrySetNamedProperty(globObj_, "on", eventsObj);
    jerry_release_value(eventsObj);

    JerrySetStringProperty(attrsObj_, "type", "surface");
    Component *component = GetRenderedComponent(componentNameId_);
    EXPECT_NE(nullptr, component);
    if (component == nullptr) {
        TDD_CASE_END();
        return;
    }
    /* *
     * @tc.expected: step2. onload fires synchronously after the first render.
     */
    EXPECT_TRUE(g_onloadFired);

    /* *
     * @tc.expected: step3. ondestroy fires when the component is released.
     */
    ReleaseComponent(component);
    component = nullptr;
    EXPECT_TRUE(g_ondestroyFired);

    /* reset the events binding so later cases are not affected */
    jerry_value_t emptyEvents = jerry_create_object();
    JerrySetNamedProperty(globObj_, "on", emptyEvents);
    jerry_release_value(emptyEvents);
    TDD_CASE_END();
}

#ifdef TDD_ASSERTIONS
/**
 * @tc.name: ComponentXComponentCreateTest001
 * @tc.desc: Verify <xcomponent type="surface"> creates a ready UIXComponentView.
 */
HWTEST_F(XComponentTddTest, xcomponent001, TestSize.Level1)
{
    XComponentTddTest::ComponentXComponentCreateTest001();
}

/**
 * @tc.name: ComponentXComponentGeometryTest002
 * @tc.desc: Verify the staticStyle size is applied to the native view.
 */
HWTEST_F(XComponentTddTest, xcomponent002, TestSize.Level1)
{
    XComponentTddTest::ComponentXComponentGeometryTest002();
}

/**
 * @tc.name: ComponentXComponentTypeRejectTest003
 * @tc.desc: Verify type != surface is rejected and embedded NUL is not accepted.
 */
HWTEST_F(XComponentTddTest, xcomponent003, TestSize.Level1)
{
    XComponentTddTest::ComponentXComponentTypeRejectTest003();
}

/**
 * @tc.name: ComponentXComponentMultiInstanceTest004
 * @tc.desc: Verify multiple instances get distinct surface ids.
 */
HWTEST_F(XComponentTddTest, xcomponent004, TestSize.Level1)
{
    XComponentTddTest::ComponentXComponentMultiInstanceTest004();
}

/**
 * @tc.name: ComponentXComponentSurfaceIdApiTest005
 * @tc.desc: Verify getXComponentSurfaceId matches the view id and returns an
 *           empty string before the surface is ready.
 */
HWTEST_F(XComponentTddTest, xcomponent005, TestSize.Level1)
{
    XComponentTddTest::ComponentXComponentSurfaceIdApiTest005();
}

/**
 * @tc.name: ComponentXComponentLifecycleTest006
 * @tc.desc: Verify onload fires after render and ondestroy fires on release.
 */
HWTEST_F(XComponentTddTest, xcomponent006, TestSize.Level1)
{
    XComponentTddTest::ComponentXComponentLifecycleTest006();
}
#endif // TDD_ASSERTIONS

#endif // FEATURE_COMPONENT_XCOMPONENT
} // namespace ACELite
} // namespace OHOS
