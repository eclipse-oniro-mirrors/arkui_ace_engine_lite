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

#ifndef OHOS_ACELITE_BYTECODE_CACHE_H
#define OHOS_ACELITE_BYTECODE_CACHE_H

#include <cstdint>
#include <cstring>
#include "js_fwk_common.h"
#include "securec.h"
#include "jerryscript.h"
#include "jerryscript-snapshot.h"
#include "ace_log.h"
#include "bytecode_cache_config.h"
#include "memory_heap.h"

namespace OHOS {
namespace ACELite {

/**
 * LRU bytecode cache for the app preload + page re-entry
 * speed-up. Pure data structure layer (L1): always compiled, contains no
 * feature switch macro. Behavioral owners (when to Put / MarkRun / Clear)
 * live in the preload feature layer.
 *
 * Two entry kinds are supported:
 *  - snapshot bytecode (loaded via jerry_load_snapshot, released via
 *    jerry_deref_loaded_snapshot)
 *  - parsed source function (jerry_value_t, released via jerry_release_value)
 */
class BytecodeCache final : public MemoryHeap {
public:
    static BytecodeCache *GetInstance()
    {
        static BytecodeCache instance;
        return &instance;
    }

    const void *Find(const char *path)
    {
        if (path == nullptr) {
            return nullptr;
        }
        CacheEntry *entry = FindEntry(path);
        if (entry == nullptr) {
            return nullptr;
        }
        MoveToHead(entry);
        return entry->bytecode;
    }

    void Put(const char *path, void *bytecode, bool isSnapshot)
    {
        if (path == nullptr || bytecode == nullptr) {
            return;
        }
        CacheEntry *existing = FindEntry(path);
        if (existing != nullptr) {
            ReleaseEntry(existing);
            RemoveFromList(existing);
            ACE_FREE(existing);
            count_--;
        }
        // count_ > 0 guard: with a degenerate maxSize_ of 0 the plain
        // "count_ >= maxSize_" condition is never false and EvictTail()
        // is a no-op on the empty list — the loop would spin forever.
        // The guard lets it always drain to the exit condition instead.
        while (count_ > 0 && count_ >= maxSize_) {
            EvictTail();
        }
        CacheEntry *entry = static_cast<CacheEntry *>(ace_malloc(sizeof(CacheEntry)));
        if (entry == nullptr) {
            return;
        }
        if (strncpy_s(entry->path, sizeof(entry->path), path, sizeof(entry->path) - 1) != 0) {
            ace_free(entry);
            return;
        }
        entry->path[sizeof(entry->path) - 1] = '\0';
        entry->bytecode = bytecode;
        entry->isSnapshot = isSnapshot;
        entry->alreadyRun = false;
        entry->cachedResult = nullptr;
        entry->prev = nullptr;
        entry->next = nullptr;
        InsertAtHead(entry);
        count_++;
    }

    void Clear()
    {
        CacheEntry *current = head_;
        while (current != nullptr) {
            CacheEntry *next = current->next;
            ReleaseEntry(current);
            ACE_FREE(current);
            current = next;
        }
        head_ = nullptr;
        tail_ = nullptr;
        count_ = 0;
    }

    void SetMaxSize(uint8_t size)
    {
        // A capacity of 0 is clamped to 1: with maxSize_ == 0 the eviction
        // loop in Put() can never satisfy "count_ >= maxSize_" being false
        // (count_ >= 0 always holds) while EvictTail() no-ops on the empty
        // list — Put() would spin forever on the next insert.
        maxSize_ = (size == 0) ? 1 : size;
        // Shrinking below the current entry count evicts eagerly, so the
        // invariant count_ < maxSize_ (IsFull() == false) holds right away
        // instead of only after the next Put().
        while (count_ >= maxSize_) {
            EvictTail();
        }
    }

    bool IsFull() const
    {
        return count_ >= maxSize_;
    }

    uint8_t GetCount() const
    {
        return count_;
    }

    uint8_t GetMaxSize() const
    {
        return maxSize_;
    }

    void MarkRun(const char *path, void *result)
    {
        CacheEntry *entry = FindEntry(path);
        if (entry == nullptr || result == nullptr) {
            return;
        }
        // Release old cached result if re-running
        if (entry->cachedResult != nullptr) {
            jerry_release_value(static_cast<jerry_value_t>(reinterpret_cast<uintptr_t>(entry->cachedResult)));
            entry->cachedResult = nullptr;
        }
        // Acquire the result so it survives even if the caller (router/InitEnvironment)
        // releases their reference on page destroy. Without this, the cached result
        // becomes a dangling pointer after the first page destroy + GC cycle.
        jerry_value_t acquired = jerry_acquire_value(
            static_cast<jerry_value_t>(reinterpret_cast<uintptr_t>(result)));
        entry->alreadyRun = true;
        entry->cachedResult = reinterpret_cast<void *>(static_cast<uintptr_t>(acquired));
    }

    bool IsAlreadyRun(const char *path)
    {
        CacheEntry *entry = FindEntry(path);
        return (entry != nullptr) && entry->alreadyRun;
    }

    void *GetCachedResult(const char *path)
    {
        CacheEntry *entry = FindEntry(path);
        return (entry != nullptr) ? entry->cachedResult : nullptr;
    }

    /**
     * Clear cached run result (cachedResult + alreadyRun) for a page.
     * The parsed function (bytecode) is kept for fast jerry_run on next visit.
     * Called by ReleaseHistoryPageResource to ensure next visit creates a fresh
     * page model (the old model's component tree was freed during page destroy).
     */
    void ClearResult(const char *path)
    {
        CacheEntry *entry = FindEntry(path);
        if (entry == nullptr) {
            HILOG_INFO(HILOG_MODULE_ACE, "[ACE] ClearResult: entry not found for %s", path);
            return;
        }
        HILOG_INFO(HILOG_MODULE_ACE, "[ACE] ClearResult: clearing %s (alreadyRun=%d)", path, entry->alreadyRun);
        if (entry->cachedResult != nullptr) {
            jerry_release_value(static_cast<jerry_value_t>(reinterpret_cast<uintptr_t>(entry->cachedResult)));
            entry->cachedResult = nullptr;
        }
        entry->alreadyRun = false;
    }
    /**
     * EvaluateFile rewrites the suffix (.bc<->.js) in place
     * inside the caller's path buffer when the primary file is missing, so the cache
     * key recorded at Eval time may use the opposite suffix of jsPagePath_. Clear
     * both variants so the stale cachedResult of a destroyed page is always released.
     * NOTE: may mutate the buffer (flips the suffix), same as EvaluateFile does.
     */
    void ClearResultBothSuffixes(char *path)
    {
        if (path == nullptr) {
            return;
        }
        ClearResult(path);
        size_t len = strlen(path);
        const uint8_t suffixLen = sizeof(".js") - 1; // ".bc" and ".js" are equally long
        if (len < suffixLen) {
            return;
        }
        const char * const another =
            (strcmp(path + (len - suffixLen), ".js") == 0) ? ".bc" : ".js";
        if (strcpy_s(path + (len - suffixLen), suffixLen + 1, another) != EOK) {
            return;
        }
        ClearResult(path);
    }

    /**
     * Drop every cached run result (cachedResult + alreadyRun) while keeping
     * the parsed bytecode entries. Called from OnCleanup: RUN_AND_CACHE page
     * results survive router destroy and must not leak into the next app
     * session. Idempotent: ClearResult nulls cachedResult, so entries
     * already cleared (e.g. app.js) are not double-released.
     */
    void ClearAllResults()
    {
        int cleared = 0;
        CacheEntry *current = head_;
        while (current != nullptr) {
            if (current->cachedResult != nullptr) {
                jerry_release_value(static_cast<jerry_value_t>(reinterpret_cast<uintptr_t>(current->cachedResult)));
                current->cachedResult = nullptr;
                cleared++;
            }
            current->alreadyRun = false;
            current = current->next;
        }
        HILOG_INFO(HILOG_MODULE_ACE, "[ACE] ClearAllResults: cleared %d run results", cleared);
    }

private:
    struct CacheEntry {
        char path[BC_CACHE_MAX_PATH_LEN];
        void *bytecode;
        bool isSnapshot;
        bool alreadyRun;
        void *cachedResult;
        CacheEntry *prev;
        CacheEntry *next;
    };

    BytecodeCache() : head_(nullptr), tail_(nullptr), maxSize_(BC_DEFAULT_MAX_CACHED_PAGES), count_(0) {}
    ~BytecodeCache() { Clear(); }

    CacheEntry *FindEntry(const char *path)
    {
        CacheEntry *current = head_;
        while (current != nullptr) {
            if (strcmp(current->path, path) == 0) {
                return current;
            }
            current = current->next;
        }
        return nullptr;
    }

    void InsertAtHead(CacheEntry *entry)
    {
        entry->prev = nullptr;
        entry->next = head_;
        if (head_ != nullptr) {
            head_->prev = entry;
        } else {
            tail_ = entry;
        }
        head_ = entry;
    }

    void RemoveFromList(CacheEntry *entry)
    {
        if (entry->prev != nullptr) {
            entry->prev->next = entry->next;
        } else {
            head_ = entry->next;
        }
        if (entry->next != nullptr) {
            entry->next->prev = entry->prev;
        } else {
            tail_ = entry->prev;
        }
    }

    void MoveToHead(CacheEntry *entry)
    {
        if (entry == head_) {
            return;
        }
        RemoveFromList(entry);
        InsertAtHead(entry);
    }

    void EvictTail()
    {
        if (tail_ == nullptr) {
            return;
        }
        CacheEntry *victim = tail_;
        RemoveFromList(victim);
        ReleaseEntry(victim);
        ACE_FREE(victim);
        count_--;
    }

    void ReleaseEntry(CacheEntry *entry)
    {
        if (entry->bytecode != nullptr) {
            if (entry->isSnapshot) {
                jerry_deref_loaded_snapshot(entry->bytecode);
            } else {
                jerry_release_value(static_cast<jerry_value_t>(reinterpret_cast<uintptr_t>(entry->bytecode)));
            }
            entry->bytecode = nullptr;
        }
        if (entry->cachedResult != nullptr) {
            jerry_release_value(static_cast<jerry_value_t>(reinterpret_cast<uintptr_t>(entry->cachedResult)));
            entry->cachedResult = nullptr;
        }
    }

    CacheEntry *head_;
    CacheEntry *tail_;
    uint8_t maxSize_;
    uint8_t count_;
};

} // namespace ACELite
} // namespace OHOS

#ifdef __cplusplus
extern "C" {
#endif
// Thin C wrapper for the ability-side preload manager to query/adjust the cache.
// Implementation in bytecode_cache.cpp (compiled into libace_lite)
void AceBytecodeCacheSetMaxSize(unsigned char size);
#ifdef __cplusplus
}
#endif

#endif // OHOS_ACELITE_BYTECODE_CACHE_H
