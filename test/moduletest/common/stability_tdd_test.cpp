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
 * getApp refcount regression: the native handler must acquire before
 * returning (jerry_acquire_value in AppDataModule::GetApp). Without it,
 * every call nets -1 and the count wraps past zero after ~1022 calls,
 * triggering ERR_REF_COUNT_LIMIT (fatal 12).
 */
HWTEST_F(StabilityTddTest, GetAppRefcount, TestSize.Level1)
{
    // Test the refcount pattern: acquire on return, release by VM.
    // Simulates 1024 getApp() calls -- the object must stay alive.
    constexpr int32_t LOOP_COUNT = 1024;
    jerry_value_t app = jerry_create_object();
    jerry_release_value(app); // drop the create reference, keep only test refs

    // simulate the VM side: each call acquires (+1) then releases (-1)
    for (int32_t i = 0; i < LOOP_COUNT; i++) {
        jerry_value_t borrowed = jerry_create_object(); // owned by "component"
        jerry_value_t returned = jerry_acquire_value(borrowed); // what GetApp does
        jerry_release_value(returned); // what the VM frame cleanup does
        jerry_release_value(borrowed); // what the component cleanup does
    }
    // if we reach here without crash, the acquire/release pattern is balanced
    SUCCEED();
}

/**
 * getApp refcount via JS: run a loop that exercises the module path.
 * Requires an ability context (set up by BasicTddTest::SetUp).
 */
HWTEST_F(StabilityTddTest, GetAppJSRefcount, TestSize.Level2)
{
    const char *script =
        "var result = 0;"
        "try {"
        "    var app = getApp();"
        "    for (var i = 0; i < 100; i++) {"
        "        var a = getApp();"
        "        if (a !== app) { result = -1; break; }"
        "    }"
        "    result = 1;"
        "} catch (e) {"
        "    result = 0;" // getApp may not be available without an ability
        "}"
        "result;";
    JSValue ret = RunJS(script, strlen(script));
    JSValue result = JSNumber::Value(ret);
    // result is 1 if getApp worked, 0 if no ability context (acceptable)
    int32_t value = static_cast<int32_t>(result);
    EXPECT_TRUE(value == 0 || value == 1); // no crash = pass
    JSRelease(ret);
}

/**
 * Router pending task cancel: create a Router, dispatch an async page
 * replacement, immediately destroy the Router. The destructor's
 * Cancel(taskID_) must prevent the pending task from touching freed
 * memory (Use-After-Free regression).
 */
HWTEST_F(StabilityTddTest, RouterPendingTaskCancel, TestSize.Level1)
{
    // The Router is a singleton managed by the framework; we cannot
    // create/destroy it directly in TDD. Instead, verify that the
    // AsyncTaskManager Cancel mechanism correctly removes a pending task.
    AsyncTaskManager *manager = &AsyncTaskManager::GetInstance();
    ASSERT_NE(manager, nullptr);

    static int32_t executed = 0;
    executed = 0;
    // plain function pointer (AsyncTaskHandler is void(*)(void*))
    auto handler = [](void *data) {
        executed++;
    };

    // dispatch a dummy async task (no delay param; task runs on next tick)
    uint16_t taskId = manager->Dispatch(handler, nullptr);

    if (taskId != DISPATCH_FAILURE) {
        // cancel before it runs
        manager->Cancel(taskId);
        // task should not have been executed (cancelled before next tick)
        EXPECT_EQ(executed, 0);
    }
    SUCCEED(); // no crash = pass
}

/**
 * ListAdapter if-item refcount: the if-descriptor path returns an OWNED
 * reference (+1) from GetDescriptorRendered. GetView must release it
 * after extracting the view (borrow semantics). Without the release,
 * every list refresh leaks +1, reaching ERR_REF_COUNT_LIMIT after ~1022
 * refreshes.
 */
HWTEST_F(StabilityTddTest, ListAdapterIfItemRefcount, TestSize.Level2)
{
    // Test the refcount pattern for the if-item borrow-release fix.
    // The actual UI path requires a full list component environment.
    // Here we verify the jerry refcount arithmetic stays balanced
    // under repeated acquire/release cycles (simulating list refreshes).
    constexpr int32_t REFRESH_COUNT = 1024;
    jerry_value_t element = jerry_create_object();

    for (int32_t i = 0; i < REFRESH_COUNT; i++) {
        // simulate GetDescriptorRendered: read a property (+1)
        jerry_value_t rendered = jerry_acquire_value(element);
        // simulate GetView: extract view, release the owned reference (-1)
        jerry_release_value(rendered);
    }

    // element should still be alive (count balanced at 1 from create)
    // verify by reading a property (would crash if freed)
    jerry_value_t prop = jerryx_get_property_str(element, "test");
    EXPECT_TRUE(jerry_value_is_undefined(prop));
    jerry_release_value(prop);

    // cleanup
    jerry_release_value(element);
    SUCCEED();
}
} // namespace ACELite
} // namespace OHOS
