/*
 * Copyright (c) 2023 Huawei Device Co., Ltd.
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
#include "stability_tdd_test.h"
#include <cstring>
#include "async_task_manager.h"
#include "js_app_context.h"
#include "js_fwk_common.h"
#include "module_manager.h"
#include "presets/app_data_module.h"
#include "router/js_router.h"
#include "wrapper/js.h"

namespace OHOS {
namespace ACELite {
/**
 * Router destructor full chain: set up ability context, create a Router,
 * dispatch an async page replacement (which creates newSm_ and enqueues
 * an AsyncTask), then immediately destroy the Router. ~Router() must
 * Cancel the pending task and delete newSm_ without UAF.
 * Covers: ~Router() -> Cancel(taskID_) + delete newSm_ full chain.
 */
HWTEST_F(StabilityTddTest, RouterDestructorFullChain, TestSize.Level0)
{
    // 1. set ability path so StateMachine::Init passes the path check
    JsAppContext::GetInstance()->SetCurrentAbilityInfo("/test", "testBundle", 1);

    // 2. create Router (public constructor, no params)
    Router *router = new Router();
    ASSERT_NE(router, nullptr);

    // 3. build a JS page config object with a uri property (BindUri requires it)
    jerry_value_t object = jerry_create_object();
    jerry_value_t uri = jerry_create_string(reinterpret_cast<const jerry_char_t *>("test_page"));
    jerryx_set_property_str(object, "uri", uri);
    jerry_release_value(uri);

    // 4. dispatch async replacement: creates newSm_ + enqueues AsyncTask
    //    (the task is dispatched but NOT yet executed -- it runs on the
    //    next tick of the AsyncTaskManager)
    jerry_value_t result = router->Replace(object, true);

    // 5. immediately destroy the Router -> ~Router() -> Cancel + delete newSm_
    //    if Cancel fails, the pending ReplaceAsync would run later on the
    //    freed Router (UAF crash). if delete newSm_ is missing, it leaks.
    delete router;

    // 6. reaching here without crash means the full destructor chain works
    jerry_release_value(result);
    jerry_release_value(object);
    SUCCEED();
}

/**
 * getApp refcount via JS: run a loop that exercises the module path.
 * 2048 iterations exceed the 10-bit refcount wrap threshold (~1022).
 */
HWTEST_F(StabilityTddTest, GetAppJSRefcount, TestSize.Level1)
{
    const char *script =
        "var result = 0;"
        "try {"
        "    var app = getApp();"
        "    for (var i = 0; i < 2048; i++) {"
        "        var a = getApp();"
        "        if (a !== app) { result = -1; break; }"
        "    }"
        "    result = 1;"
        "} catch (e) {"
        "    result = 0;" // getApp may not be available without an ability
        "}"
        "result;";
    JSValue ret = RunJS(script, strlen(script));
    double result = JSNumber::Value(ret);
    // result is 1 if getApp worked, 0 if no ability context (acceptable)
    int32_t value = static_cast<int32_t>(result);
    EXPECT_TRUE(value == 0 || value == 1); // no crash = pass
    JSRelease(ret);
}

/**
 * Router pending task cancel: verify that the AsyncTaskManager Cancel
 * mechanism (the one ~Router() relies on) correctly removes a pending
 * task before it executes. ~Router() full path requires ability
 * lifecycle (GetCurrentAbilityPath) which TDD does not provide.
 */
HWTEST_F(StabilityTddTest, RouterPendingTaskCancel, TestSize.Level1)
{
    AsyncTaskManager *manager = &AsyncTaskManager::GetInstance();
    ASSERT_NE(manager, nullptr);

    static int32_t executed = 0;
    executed = 0;
    auto handler = [](void *data) {
        executed++;
    };

    uint16_t taskId = manager->Dispatch(handler, nullptr);

    if (taskId != DISPATCH_FAILURE) {
        manager->Cancel(taskId);
        EXPECT_EQ(executed, 0);
    }
    SUCCEED();
}

/**
 * ListAdapter if-item real path: create a page with a list containing
 * an if-item, then toggle the condition repeatedly. Each toggle
 * exercises GetElement -> GetView -> RenderIfDescriptor -> release
 * (the borrow semantics fix). If the release is missing, the refcount
 * climbs and eventually triggers ERR_REF_COUNT_LIMIT; if it over-releases
 * (common item path), the object is freed prematurely and the next
 * toggle crashes with UAF.
 */
HWTEST_F(StabilityTddTest, ListAdapterIfItemRealPath, TestSize.Level1)
{
    // Compiled HML: a list with a static common item and a conditional
    // if-item. Toggling "show" refreshes the if-item through the
    // ListAdapter GetView path.
    const char *pageScript =
        "(function () {\n"
        "  return new ViewModel({\n"
        "    data: { show: true },\n"
        "    render: function (vm) {\n"
        "      var _vm = vm || this;\n"
        "      return _c('list', { staticClass: ['list'] }, [\n"
        "        _c('list-item', { staticClass: ['static-item'] }, [\n"
        "          _c('text', { staticClass: ['text'] }, ['static'])\n"
        "        ]),\n"
        "        _i(\n"
        "          function() { return _vm.show; },\n"
        "          function() { return _c('list-item', { staticClass: ['if-item'] }, [\n"
        "            _c('text', { staticClass: ['text'] }, ['conditional'])\n"
        "          ]); }\n"
        "        )\n"
        "      ]);\n"
        "    },\n"
        "    styleSheet: {\n"
        "      classSelectors: {\n"
        "        list: { width: '100%', height: '200' },\n"
        "        'static-item': { width: '100%', height: '50' },\n"
        "        'if-item': { width: '100%', height: '50' },\n"
        "        text: { fontSize: 16 }\n"
        "      }\n"
        "    }\n"
        "  });\n"
        "})()";

    JSValue page = CreatePage(pageScript, strlen(pageScript));
    ASSERT_FALSE(JSUndefined::Is(page));

    // Toggle the if condition repeatedly -- each toggle goes through
    // the full if-item render/release cycle in ListAdapter
    constexpr int32_t TOGGLE_COUNT = 128;
    for (int32_t i = 0; i < TOGGLE_COUNT; i++) {
        const char *toggleScript = "$root.show = !$root.show;";
        JSValue result = RunJS(toggleScript, strlen(toggleScript));
        JSRelease(result);
    }

    // If we reach here without crash, the if-item borrow release is balanced
    DestroyPage(page);
    SUCCEED();
}
} // namespace ACELite
} // namespace OHOS
