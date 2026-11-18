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

#include "preload_seam.h"

namespace OHOS {
namespace ACELite {
/**
 * FEAT-20260729-001: default seam binding, compiled whenever the app preload
 * feature is disabled (or its implementation module is not selected by the
 * build). Serving the plain base object means every seam method answers with
 * its inline default, which is exactly the upstream engine behavior.
 */
PreloadSeam *PreloadSeam::Get()
{
    static PreloadSeam nullSeam;
    return &nullSeam;
}
} // namespace ACELite
} // namespace OHOS
