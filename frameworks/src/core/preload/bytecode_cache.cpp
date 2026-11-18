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

#include "bytecode_cache.h"
#include "fatal_handler.h"

extern "C" void AceBytecodeCacheSetMaxSize(unsigned char size)
{
    OHOS::ACELite::BytecodeCache::GetInstance()->SetMaxSize(static_cast<uint8_t>(size));
}

extern "C" bool AceBytecodeCacheIsFull(void)
{
    return OHOS::ACELite::BytecodeCache::GetInstance()->IsFull();
}

extern "C" unsigned char AceBytecodeCacheEntryCount(void)
{
    return OHOS::ACELite::BytecodeCache::GetInstance()->GetCount();
}

extern "C" unsigned char AceBytecodeCacheGetMaxSize(void)
{
    return OHOS::ACELite::BytecodeCache::GetInstance()->GetMaxSize();
}

extern "C" void AceBytecodeCacheClear(void)
{
    OHOS::ACELite::BytecodeCache::GetInstance()->Clear();
}

extern "C" void AceResetFatalFlags(void)
{
    OHOS::ACELite::FatalHandler::GetInstance().SetExitingFlag(false);
}
