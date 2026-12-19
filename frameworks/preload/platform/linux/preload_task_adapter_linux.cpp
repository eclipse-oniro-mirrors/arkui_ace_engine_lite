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

#include "preload_task_adapter.h"
#include "preload_protocol.h"
#include "ace_log.h"
#include "securec.h"

#if defined(__LITEOS_M__)
#error "preload_task_adapter_linux.cpp is the multi-process file backend; \
build platform/liteos_m/preload_task_adapter_liteos_m.cpp instead"
#endif

/* ============================================================================
 * Linux / LiteOS-A platform: file-based state + FIFO blocking.
 * Cross-process: the ability manager service and the app are different
 * processes. The state registry and the handshake layout are defined once in
 * preload_protocol.h; this file is only the transport.
 * ========================================================================== */
#include <cstdlib>
#include <cstring>
#include <cstdio>
#include <unistd.h>
#include <cerrno>
#include <sys/stat.h>
#include <sys/types.h>
#include <fcntl.h>
#include <dirent.h>

#define POLL_INTERVAL_US 200000

// Resume probes the suspend FIFO a few times before giving up: the app
// publishes SUSPENDED before it creates the FIFO and blocks on open(O_RDONLY),
// so a single immediate probe can fail while the app is still arriving.
// 10 probes x 50ms = ~500ms worst case (the remaining app-side work after
// SUSPENDED is published is a handful of syscalls).
#define RESUME_PROBE_RETRIES 10
#define RESUME_PROBE_INTERVAL_US 50000

/**
 * Bundle names become file names under PRELOAD_STATE_DIR (state files and
 * resume FIFOs), so anything that could escape that directory is rejected
 * here — no separators, no traversal, strict allow-list. This is the single
 * chokepoint for every adapter entry on both processes (the ability manager
 * consumes the bundle name straight from the StartAbility IPC want); a
 * rejected name yields an empty path and every open/mkfifo/remove below
 * fails on it (fail closed, same as the existing overflow behavior).
 */
static bool IsValidBundleName(const char *bundleName)
{
    if (bundleName == nullptr || bundleName[0] == '\0') {
        return false;
    }
    // Leave room for the directory, the '/', the longest suffix and the NUL.
    if (strlen(bundleName) >= PRELOAD_PROTOCOL_PATH_MAX - sizeof(PRELOAD_STATE_DIR) -
                                 sizeof(PRELOAD_STATE_FILE_SUFFIX)) {
        return false;
    }
    for (const char *p = bundleName; *p != '\0'; p++) {
        char c = *p;
        bool allowed = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                       (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-';
        if (!allowed) {
            return false;
        }
    }
    return true;
}

static void GetStateFilePath(char *buf, int bufSize, const char *bundleName)
{
    if (!IsValidBundleName(bundleName)) {
        buf[0] = '\0';
        return;
    }
    if (snprintf_s(buf, bufSize, bufSize, "%s/%s%s", PRELOAD_STATE_DIR, bundleName,
                   PRELOAD_STATE_FILE_SUFFIX) < 0) {
        buf[0] = '\0';
    }
}

static void GetFifoPath(char *buf, int bufSize, const char *bundleName)
{
    if (!IsValidBundleName(bundleName)) {
        buf[0] = '\0';
        return;
    }
    if (snprintf_s(buf, bufSize, bufSize, "%s/%s%s", PRELOAD_STATE_DIR, bundleName,
                   PRELOAD_FIFO_FILE_SUFFIX) < 0) {
        buf[0] = '\0';
    }
}

static bool WriteStateFile(const char *path, const char *content)
{
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, PRELOAD_FILE_MODE);
    if (fd < 0) {
        HILOG_ERROR(HILOG_MODULE_ACE, "PreloadAdapter: open(%s) failed: %s", path, strerror(errno));
        return false;
    }
    (void)write(fd, content, strlen(content));
    (void)close(fd);
    (void)chmod(path, PRELOAD_FILE_MODE);
    return true;
}

static bool ReadStateFile(const char *path, char *buf, int bufSize)
{
    int fd = open(path, O_RDONLY);
    if (fd < 0) {
        return false;
    }
    ssize_t n = read(fd, buf, bufSize - 1);
    if (n < 0) {
        (void)close(fd);
        return false;
    }
    buf[n] = '\0';
    while (n > 0 && (buf[n - 1] == '\n' || buf[n - 1] == '\r' || buf[n - 1] == ' ')) {
        buf[--n] = '\0';
    }
    (void)close(fd);
    return true;
}

static bool EnsurePreloadDir()
{
    struct stat st;
    if (stat(PRELOAD_STATE_DIR, &st) == 0) {
        (void)chmod(PRELOAD_STATE_DIR, PRELOAD_DIR_MODE);
        return true;
    }
    if (mkdir(PRELOAD_STATE_DIR, PRELOAD_DIR_MODE) != 0 && errno != EEXIST) {
        HILOG_ERROR(HILOG_MODULE_ACE, "PreloadAdapter: mkdir(%s) failed: %s", PRELOAD_STATE_DIR,
                    strerror(errno));
        return false;
    }
    (void)chmod(PRELOAD_STATE_DIR, PRELOAD_DIR_MODE);
    return true;
}

/**
 * Maps raw state-registry content to the state machine. Accepts the
 * "SUSPENDED:<pid>" form (prefix match) and the bare words. Returns
 * PRELOAD_STATE_UNKNOWN for anything else (including empty content), never
 * guesses.
 */
static PreloadState PreloadProtocolStateFromContent(const char *content)
{
    if (content == nullptr) {
        return PRELOAD_STATE_UNKNOWN;
    }
    if (strncmp(content, PRELOAD_STATE_WORD_SUSPENDED,
                sizeof(PRELOAD_STATE_WORD_SUSPENDED) - 1) == 0) {
        return PRELOAD_STATE_SUSPENDED;
    }
    if (strcmp(content, PRELOAD_STATE_WORD_REGISTERED) == 0) {
        return PRELOAD_STATE_REGISTERED;
    }
    if (strcmp(content, PRELOAD_STATE_WORD_LOADING) == 0) {
        return PRELOAD_STATE_LOADING;
    }
    if (strcmp(content, PRELOAD_STATE_WORD_RESUMED) == 0) {
        return PRELOAD_STATE_RESUMED;
    }
    if (strcmp(content, PRELOAD_STATE_WORD_IDLE) == 0) {
        return PRELOAD_STATE_IDLE;
    }
    return PRELOAD_STATE_UNKNOWN;
}

/** Maps the current state-file content onto the protocol state machine. */
static PreloadState ReadState(const char *path)
{
    char buf[64];
    if (!ReadStateFile(path, buf, sizeof(buf))) {
        return PRELOAD_STATE_UNKNOWN; // no entry on the wire
    }
    return PreloadProtocolStateFromContent(buf);
}

bool PreloadTaskAdapterRegister(const char *bundleName)
{
    if (bundleName == nullptr) {
        return false;
    }
    if (!EnsurePreloadDir()) {
        HILOG_ERROR(HILOG_MODULE_ACE, "PreloadAdapter: cannot create %s", PRELOAD_STATE_DIR);
        return false;
    }
    char path[PRELOAD_PROTOCOL_PATH_MAX];
    GetStateFilePath(path, sizeof(path), bundleName);
    if (!WriteStateFile(path, PRELOAD_STATE_WORD_REGISTERED)) {
        HILOG_ERROR(HILOG_MODULE_ACE, "PreloadAdapter: failed to write state file for %s", bundleName);
        return false;
    }
    HILOG_INFO(HILOG_MODULE_ACE, "PreloadAdapter: registered %s", bundleName);
    return true;
}

bool PreloadTaskAdapterSuspend(const char *bundleName)
{
    if (bundleName == nullptr) {
        return false;
    }
    EnsurePreloadDir();

    char statePath[PRELOAD_PROTOCOL_PATH_MAX];
    char fifoPath[PRELOAD_PROTOCOL_PATH_MAX];
    GetStateFilePath(statePath, sizeof(statePath), bundleName);
    GetFifoPath(fifoPath, sizeof(fifoPath), bundleName);

    // Write SUSPENDED state so Resume knows we're ready
    char stateBuf[32];
    if (snprintf_s(stateBuf, sizeof(stateBuf), sizeof(stateBuf), "%s:%d", PRELOAD_STATE_WORD_SUSPENDED,
                   static_cast<int>(getpid())) >= 0) {
        WriteStateFile(statePath, stateBuf);
    }
    HILOG_INFO(HILOG_MODULE_ACE, "PreloadAdapter: suspending %s (pid=%d, waiting on FIFO)", bundleName,
               static_cast<int>(getpid()));

    // Check if already resumed (early Resume before Suspend, see §5-11: the
    // resume side writes RESUMED first, then probes the FIFO)
    if (ReadState(statePath) == PRELOAD_STATE_RESUMED) {
        HILOG_INFO(HILOG_MODULE_ACE, "PreloadAdapter: %s already resumed before suspend", bundleName);
        return true;
    }

    // Create FIFO — app process owns it, chmod 0666 so the ability manager
    // service can open for writing
    (void)unlink(fifoPath);
    if (mkfifo(fifoPath, PRELOAD_FILE_MODE) != 0) {
        HILOG_ERROR(HILOG_MODULE_ACE, "PreloadAdapter: mkfifo(%s) failed: %s", fifoPath, strerror(errno));
        return false;
    }
    (void)chmod(fifoPath, PRELOAD_FILE_MODE);

    // open(O_RDONLY) blocks until a writer (Resume) opens the FIFO
    int fd = open(fifoPath, O_RDONLY);
    if (fd >= 0) {
        (void)close(fd);
    }
    (void)unlink(fifoPath);
    HILOG_INFO(HILOG_MODULE_ACE, "PreloadAdapter: resumed %s", bundleName);
    return true;
}

bool PreloadTaskAdapterResume(const char *bundleName)
{
    if (bundleName == nullptr) {
        return false;
    }
    char statePath[PRELOAD_PROTOCOL_PATH_MAX];
    char fifoPath[PRELOAD_PROTOCOL_PATH_MAX];
    GetStateFilePath(statePath, sizeof(statePath), bundleName);
    GetFifoPath(fifoPath, sizeof(fifoPath), bundleName);

    // Write RESUMED first (so Suspend can see it if it hasn't created the FIFO yet)
    WriteStateFile(statePath, PRELOAD_STATE_WORD_RESUMED);

    // Open FIFO for writing — this unblocks the app's open(O_RDONLY).
    // O_NONBLOCK: return immediately if no reader. An immediate probe can
    // still fail while the app is arriving: ENOENT (FIFO not created yet)
    // or ENXIO (created, reader not there yet) — retry briefly to cover
    // that window.
    int fd = -1;
    int lastErrno = 0;
    for (int i = 0; i < RESUME_PROBE_RETRIES; ++i) {
        fd = open(fifoPath, O_WRONLY | O_NONBLOCK);
        if (fd >= 0) {
            break;
        }
        lastErrno = errno;
        usleep(RESUME_PROBE_INTERVAL_US);
    }
    if (fd >= 0) {
        (void)close(fd);
        HILOG_INFO(HILOG_MODULE_ACE, "PreloadAdapter: resume via FIFO for %s", bundleName);
        return true;
    }

    if (lastErrno == ENXIO) {
        // FIFO exists but no reader ever arrived: the app is blocked in (or
        // is about to reach) open(O_RDONLY). Roll the state back to SUSPENDED
        // so the file keeps telling the truth — the next resume attempt takes
        // the SUSPENDED path, probes again and wakes the app.
        WriteStateFile(statePath, PRELOAD_STATE_WORD_SUSPENDED);
        HILOG_ERROR(HILOG_MODULE_ACE, "PreloadAdapter: no reader on fifo(%s) after %d probes: %s",
                    fifoPath, RESUME_PROBE_RETRIES, strerror(lastErrno));
        return false;
    }
    // ENOENT — the FIFO was never created: the app saw the RESUMED written
    // above and skipped suspending (normal start), or it died. Keep RESUMED:
    // for a live app that is the accurate terminal state (the next click
    // takes the fast-fail path with no extra delay); a dead app is reclaimed
    // via the normal launch and a fresh lifecycle rewrites this file.
    HILOG_ERROR(HILOG_MODULE_ACE, "PreloadAdapter: fifo(%s) missing after %d probes: %s",
                fifoPath, RESUME_PROBE_RETRIES, strerror(lastErrno));
    return false;
}

bool PreloadTaskAdapterIsRegistered(const char *bundleName)
{
    if (bundleName == nullptr) {
        return false;
    }
    char path[PRELOAD_PROTOCOL_PATH_MAX];
    GetStateFilePath(path, sizeof(path), bundleName);
    // Returns true for REGISTERED, SUSPENDED, or RESUMED
    // (RESUMED = app was preloaded and is now running, should not preload again)
    PreloadState state = ReadState(path);
    return (state == PRELOAD_STATE_REGISTERED) || (state == PRELOAD_STATE_SUSPENDED) ||
           (state == PRELOAD_STATE_RESUMED);
}

bool PreloadTaskAdapterIsSuspended(const char *bundleName)
{
    if (bundleName == nullptr) {
        return false;
    }
    char path[PRELOAD_PROTOCOL_PATH_MAX];
    GetStateFilePath(path, sizeof(path), bundleName);
    return ReadState(path) == PRELOAD_STATE_SUSPENDED;
}

bool PreloadTaskAdapterIsResumed(const char *bundleName)
{
    if (bundleName == nullptr) {
        return false;
    }
    char path[PRELOAD_PROTOCOL_PATH_MAX];
    GetStateFilePath(path, sizeof(path), bundleName);
    return ReadState(path) == PRELOAD_STATE_RESUMED;
}

bool PreloadTaskAdapterWaitForSuspend(const char *bundleName, int timeoutMs)
{
    if (bundleName == nullptr || timeoutMs <= 0) {
        return PreloadTaskAdapterIsSuspended(bundleName);
    }
    char path[PRELOAD_PROTOCOL_PATH_MAX];
    GetStateFilePath(path, sizeof(path), bundleName);
    int elapsed = 0;
    int interval = POLL_INTERVAL_US / 1000;
    while (elapsed < timeoutMs) {
        if (ReadState(path) == PRELOAD_STATE_SUSPENDED) {
            return true;
        }
        if (access(path, F_OK) != 0) {
            return false;
        }
        usleep(POLL_INTERVAL_US);
        elapsed += interval;
    }
    HILOG_ERROR(HILOG_MODULE_ACE, "PreloadAdapter: WaitForSuspend timeout %dms for %s", timeoutMs,
                bundleName);
    return false;
}

void PreloadTaskAdapterUnregister(const char *bundleName)
{
    if (bundleName == nullptr) {
        return;
    }
    char statePath[PRELOAD_PROTOCOL_PATH_MAX];
    char fifoPath[PRELOAD_PROTOCOL_PATH_MAX];
    GetStateFilePath(statePath, sizeof(statePath), bundleName);
    GetFifoPath(fifoPath, sizeof(fifoPath), bundleName);
    if (access(statePath, F_OK) == 0) {
        (void)remove(statePath);
        HILOG_INFO(HILOG_MODULE_ACE, "PreloadAdapter: unregistered %s", bundleName);
    }
    (void)unlink(fifoPath);
}

void PreloadTaskAdapterCleanupAll(void)
{
    DIR *dir = opendir(PRELOAD_STATE_DIR);
    if (dir == nullptr) {
        return;
    }
    struct dirent *ent = nullptr;
    while ((ent = readdir(dir)) != nullptr) {
        if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0) {
            continue;
        }
        char fullPath[PRELOAD_PROTOCOL_PATH_MAX];
        if (snprintf_s(fullPath, sizeof(fullPath), sizeof(fullPath), "%s/%s",
                       PRELOAD_STATE_DIR, ent->d_name) < 0) {
            continue;
        }
        (void)remove(fullPath);
    }
    closedir(dir);
    HILOG_INFO(HILOG_MODULE_ACE, "PreloadAdapter: cleaned up all stale state files");
}
