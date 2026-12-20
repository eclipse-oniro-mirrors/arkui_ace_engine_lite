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

#include "preload_resource.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <pthread.h>

#include "ace_log.h"
#include "bytecode_cache_config.h"

/** Longest /proc/meminfo line comfortably fits (key + value + unit). */
static const int MEMINFO_LINE_LEN = 160;

/** Fields parsed after "cpu": user nice system idle iowait irq softirq steal. */
static const int CPU_STAT_FIELDS = 8;

/** Line buffer for the aggregate /proc/stat "cpu" line (label + up to 10 counters). */
static const int CPU_STAT_LINE_MAX = 256;

/** Index of the "idle" counter in the /proc/stat "cpu" fields. */
static const int CPU_STAT_IDLE = 3;

/** Index of the "iowait" counter in the /proc/stat "cpu" fields. */
static const int CPU_STAT_IOWAIT = 4;

/** A valid sample must parse at least through "idle" (user nice system idle). */
static const int CPU_STAT_MIN_FIELDS = CPU_STAT_IDLE + 1;

/** Load figures are percentages; cpuLoadThreshold shares this scale. */
static const int PERCENT_SCALE = 100;

/** strtol base for decimal procfs values. */
static const int DECIMAL_BASE = 10;

struct CpuSample {
    unsigned long long total; /* all counters summed */
    unsigned long long busy;  /* everything except idle and iowait */
};

/* Differential-sampling baseline, shared across calls of PreloadResourceOk.
 * In practice only the ability manager idle thread reaches it (the app side
 * calls the memory gate only); the mutex guards the theoretical concurrent
 * caller. */
static pthread_mutex_t g_cpuMutex = PTHREAD_MUTEX_INITIALIZER;
static bool g_hasBaseline = false;
static CpuSample g_baseline = {};

static long ReadMeminfoKB(const char *key)
{
    FILE *fp = fopen("/proc/meminfo", "r");
    if (fp == nullptr) {
        return -1;
    }
    char line[MEMINFO_LINE_LEN];
    long val = -1;
    size_t keyLen = strlen(key);
    while (fgets(line, sizeof(line), fp) != nullptr) {
        if (strncmp(line, key, keyLen) == 0) {
            /* the value starts right after "MemAvailable:" (spaces skipped) */
            val = strtol(line + keyLen, nullptr, DECIMAL_BASE);
            break;
        }
    }
    (void)fclose(fp);
    return val;
}

static bool ReadCpuSample(CpuSample *sample)
{
    FILE *fp = fopen("/proc/stat", "r");
    if (fp == nullptr) {
        return false;
    }
    char line[CPU_STAT_LINE_MAX] = {0};
    if (fgets(line, sizeof(line), fp) == nullptr) {
        (void)fclose(fp);
        return false;
    }
    (void)fclose(fp);
    /* first line of /proc/stat is the aggregate "cpu <counters>" line:
     * skip the label, then take the numeric fields one by one */
    const char *cursor = strchr(line, ' ');
    if (cursor == nullptr) {
        return false;
    }
    unsigned long long fields[CPU_STAT_FIELDS] = {};
    int cnt = 0;
    while (cnt < CPU_STAT_FIELDS) {
        char *end = nullptr;
        unsigned long long value = strtoull(cursor, &end, DECIMAL_BASE);
        if (end == cursor) { /* first non-numeric token ends the scan */
            break;
        }
        fields[cnt] = value;
        cnt++;
        cursor = end;
    }
    if (cnt < CPU_STAT_MIN_FIELDS) { /* at least user nice system idle must be present */
        return false;
    }
    /* busy: user(0) nice(1) system(2) irq(5) softirq(6) steal(7);
     * not busy: idle(3) iowait(4). Short reads leave the rest at 0. */
    unsigned long long busy = 0;
    for (int i = 0; i < cnt; i++) {
        if (i != CPU_STAT_IDLE && i != CPU_STAT_IOWAIT) {
            busy += fields[i];
        }
    }
    sample->busy = busy;
    sample->total = busy + fields[CPU_STAT_IDLE] + fields[CPU_STAT_IOWAIT];
    return true;
}

bool PreloadResourceMemOk(void)
{
    const BCCacheConfig *cfg = BCCacheConfigGetInstance();
    if (cfg == nullptr || cfg->memWatermarkKB <= 0) {
        return true; /* gate disabled */
    }
    long availKB = ReadMeminfoKB("MemAvailable:");
    if (availKB < 0) {
        HILOG_WARN(HILOG_MODULE_ACE, "PreloadRes: meminfo unreadable, gate passes");
        return true; /* probe failure must not block the feature */
    }
    if (availKB < static_cast<long>(cfg->memWatermarkKB)) {
        /* %{public} keeps the numbers visible in release builds (OHOS_RELEASE
         * masks bare format specifiers as <private>) */
        HILOG_INFO(HILOG_MODULE_ACE, "PreloadRes: memory low %{public}ldKB < watermark %{public}dKB",
                   availKB, cfg->memWatermarkKB);
        return false;
    }
    return true;
}

bool PreloadResourceOk(void)
{
    const BCCacheConfig *cfg = BCCacheConfigGetInstance();
    if (cfg == nullptr) {
        return true; /* config never loaded: nothing to enforce */
    }
    /* Sample both dimensions unconditionally: the intended cadence is one
     * call per idle check (idleCheckInterval seconds), two procfs reads per
     * round are negligible, and the per-tick telemetry line below should
     * show live numbers even for a disabled dimension. */
    long availKB = ReadMeminfoKB("MemAvailable:");
    CpuSample sample = {};
    bool statOk = ReadCpuSample(&sample);

    bool memEnabled = cfg->memWatermarkKB > 0;
    bool cpuEnabled = cfg->cpuLoadThreshold > 0;

    bool memProbeOk = availKB >= 0;
    bool memOk = !memEnabled || !memProbeOk || availKB >= static_cast<long>(cfg->memWatermarkKB);
    if (memEnabled && !memProbeOk) {
        HILOG_WARN(HILOG_MODULE_ACE, "PreloadRes: meminfo unreadable, gate passes");
    }

    unsigned int busyPct = 0;
    bool busyValid = false;
    if (statOk) {
        pthread_mutex_lock(&g_cpuMutex);
        if (g_hasBaseline && sample.total > g_baseline.total &&
            sample.busy >= g_baseline.busy) {
            busyPct = static_cast<unsigned int>((sample.busy - g_baseline.busy) * PERCENT_SCALE /
                                     (sample.total - g_baseline.total));
            busyValid = true;
        }
        g_baseline = sample;
        g_hasBaseline = true;
        pthread_mutex_unlock(&g_cpuMutex);
    }
    if (cpuEnabled && !statOk) {
        HILOG_WARN(HILOG_MODULE_ACE, "PreloadRes: stat unreadable, gate passes");
    }
    /* First call after boot only establishes the sampling baseline: the
     * window is not measurable yet, so it cannot count as busy. */
    bool cpuOk = !cpuEnabled || !statOk || !busyValid ||
                 busyPct <= static_cast<unsigned int>(cfg->cpuLoadThreshold);

    bool ok = memOk && cpuOk;
    /* One telemetry line per idle check: live readings, thresholds and the
     * verdict. This is how the gate stays observable every cycle — not
     * only in the rounds where it actually blocks something. %{public}
     * keeps the numbers visible in release builds. */
    HILOG_INFO(HILOG_MODULE_ACE,
               "PreloadRes: tick mem %{public}ldKB (wm %{public}dKB) cpu %{public}u%% (th %{public}d%%) -> %{public}s",
               memProbeOk ? availKB : 0, cfg->memWatermarkKB, busyValid ? busyPct : 0,
               cfg->cpuLoadThreshold, ok ? "ok" : "defer");
    return ok;
}
