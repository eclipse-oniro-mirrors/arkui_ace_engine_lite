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

#ifndef OHOS_ACELITE_PRELOAD_PROTOCOL_H
#define OHOS_ACELITE_PRELOAD_PROTOCOL_H

#include <cstdbool>
#include <cstddef>
#include <cstring>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * FEAT-20260729-001: cross-process app-preload contract (single point of truth).
 *
 * Every process involved in app preloading (ability manager service, app
 * tasks) talks through THIS contract, no matter which kernel the build runs
 * on. The platform adapters (preload_task_adapter_*.cpp) are only different
 * TRANSPORTS of the same protocol:
 *
 *   - Linux / LiteOS-A (multi process): on-disk state registry
 *     (<dir>/<bundle>.state) plus a FIFO (<dir>/<bundle>.fifo) for the
 *     suspend/resume handshake;
 *   - LiteOS-M (single address space): the same state machine kept in RAM.
 *
 * Defined here:
 *   - the launch marker carried in Want.data (IPC transport, never a
 *     file) by which the ability manager tells a JS ability it is a preload
 *     launch;
 *   - the state registry layout, file names and permission bits;
 *   - the state words written into a state file;
 *   - the explicit state machine and its legal transitions.
 *
 * Nothing outside this header may define these values.
 */

/** Launch marker: Want.data of a preload launch carries exactly this string. */
#define PRELOAD_WANT_DATA_MAGIC "preload"

/**
 * State registry directory. Must be writable by both the ability manager
 * service and the app processes (see the permission bits below). If a
 * product's /userdata is not writable, mount a tmpfs on this path — the
 * protocol itself does not care about the backing store.
 */
#define PRELOAD_STATE_DIR "/userdata/.preload"

/** State file: PRELOAD_STATE_DIR/<bundleName>.state */
#define PRELOAD_STATE_FILE_SUFFIX ".state"

/** Resume FIFO: PRELOAD_STATE_DIR/<bundleName>.fifo */
#define PRELOAD_FIFO_FILE_SUFFIX ".fifo"

/** Longest full state/FIFO path the protocol guarantees to handle. */
#define PRELOAD_PROTOCOL_PATH_MAX 256

/** Permission bits: any app task and the ability manager may read/write. */
#define PRELOAD_DIR_MODE 0777
#define PRELOAD_FILE_MODE 0666

/**
 * State words written into a state file. "SUSPENDED" carries the suspending
 * pid as metadata: the file content is "SUSPENDED:<pid>" — the word decides
 * the state, the pid is for diagnostics only.
 */
#define PRELOAD_STATE_WORD_IDLE "IDLE"
#define PRELOAD_STATE_WORD_REGISTERED "REGISTERED"
#define PRELOAD_STATE_WORD_LOADING "LOADING"
#define PRELOAD_STATE_WORD_SUSPENDED "SUSPENDED"
#define PRELOAD_STATE_WORD_RESUMED "RESUMED"

/**
 * Explicit preload task state machine.
 *
 *   IDLE → REGISTERED → LOADING → SUSPENDED → RESUMED → (unregistered) IDLE
 *
 * LOADING may be skipped: a platform may compress REGISTERED→SUSPENDED into
 * one step when bytecode loading happens inside a single suspend window
 * (the Linux file backend does this). RESUMED never goes back to REGISTERED:
 * an app that already completed a preload/resume cycle is not preloaded again
 * (IsRegistered accepts RESUMED on purpose).
 */
typedef enum {
    PRELOAD_STATE_UNKNOWN = -1, // unmapped/stale content on the wire
    PRELOAD_STATE_IDLE = 0,     // no entry (never registered / unregistered)
    PRELOAD_STATE_REGISTERED,   // registered, task not started yet
    PRELOAD_STATE_LOADING,      // task running, loading bytecode
    PRELOAD_STATE_SUSPENDED,    // bytecode loaded, waiting for the user
    PRELOAD_STATE_RESUMED       // user clicked, task resumed
} PreloadState;

#ifdef __cplusplus
}
#endif

#endif // OHOS_ACELITE_PRELOAD_PROTOCOL_H
