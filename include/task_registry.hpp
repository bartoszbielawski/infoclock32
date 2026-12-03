#pragma once
#include <Arduino.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include <watchdog_utils.hpp>

static const int kTaskRegistryMax = 24;

struct RegisteredTask {
    char name[configMAX_TASK_NAME_LEN + 4];
    TaskHandle_t handle;
    uint32_t totalStack;

    // Watchdog bookkeeping (supervisor lives in watchdog_task.cpp).
    // timeoutMs == 0 → not watched. lastSeenMs anchors the current interval,
    // graceMs extends it across planned long sleeps/waits, warned implements
    // warn-once enforcement, exited marks tasks that ended themselves.
    uint32_t timeoutMs  = 0;
    uint32_t lastSeenMs = 0;
    uint32_t graceMs    = 0;
    bool     warned     = false;
    bool     exited     = false;
};

class TaskRegistry {
public:
    enum class Verdict { Healthy, Warn, Reboot };

    static TaskRegistry& getInstance() {
        static TaskRegistry inst;
        return inst;
    }

    void add(const char* displayName, uint32_t totalStack, uint32_t watchdogTimeoutMs = 0) {
        uint32_t now = millis();
        taskENTER_CRITICAL(&mux_);
        // A task that exited and is started again (SetupHint) takes its old
        // slot back instead of using up a new one on every restart.
        RegisteredTask* slot = nullptr;
        for (int i = 0; i < count_ && !slot; i++)
            if (tasks_[i].exited && strncmp(tasks_[i].name, displayName, sizeof(tasks_[i].name)) == 0)
                slot = &tasks_[i];
        if (!slot && count_ < kTaskRegistryMax) slot = &tasks_[count_++];
        if (slot) {
            RegisteredTask& t = *slot;
            strlcpy(t.name, displayName, sizeof(t.name));
            t.handle     = xTaskGetCurrentTaskHandle();
            t.totalStack = totalStack;
            t.timeoutMs  = watchdogTimeoutMs;
            t.lastSeenMs = now;
            t.graceMs    = 0;
            t.warned     = false;
            t.exited     = false;
        }
        taskEXIT_CRITICAL(&mux_);
    }

    // Refresh the caller's heartbeat; ends any grace window and any warn state.
    void beat() {
        uint32_t now = millis();
        taskENTER_CRITICAL(&mux_);
        RegisteredTask* t = findLocked(xTaskGetCurrentTaskHandle());
        if (t) { t->lastSeenMs = now; t->graceMs = 0; t->warned = false; }
        taskEXIT_CRITICAL(&mux_);
    }

    // Announce a planned sleep/wait of up to `ms` starting now (cleared on the
    // next beat). Only raises the allowance, never lowers it.
    void extend(uint32_t ms) {
        taskENTER_CRITICAL(&mux_);
        RegisteredTask* t = findLocked(xTaskGetCurrentTaskHandle());
        if (t && ms > t->graceMs) t->graceMs = ms;
        taskEXIT_CRITICAL(&mux_);
    }

    // Raise the grace of one specific task (by handle): it is blocked behind a
    // shared resource for up to `ms`, which is not a hang. This is how the
    // display owners keep the watchdog quiet for the tasks queued behind them
    // (ResourceManager::renewHold) without blinding it for everyone else.
    void extendForHandle(TaskHandle_t handle, uint32_t ms) {
        taskENTER_CRITICAL(&mux_);
        RegisteredTask* t = findLocked(handle);
        if (t && t->timeoutMs && !t->exited && ms > t->graceMs) t->graceMs = ms;
        taskEXIT_CRITICAL(&mux_);
    }

    // The caller's task is about to delete itself — stop watching it. The
    // handle is cleared so nothing queries the deleted task (its TCB is freed).
    void markExited() {
        taskENTER_CRITICAL(&mux_);
        RegisteredTask* t = findLocked(xTaskGetCurrentTaskHandle());
        if (t) { t->exited = true; t->handle = nullptr; }
        taskEXIT_CRITICAL(&mux_);
    }

    // Supervisor: classify the first stale watched task found.
    // Warn: first stale check for that task (warn state is set).
    // Reboot: stale again while still warned.
    // Healthy: nothing stale — note a previously warned task is only forgiven
    // by an actual beat(), not merely by falling back under its deadline.
    Verdict evaluate(uint32_t nowMs, const char** nameOut) {
        Verdict verdict = Verdict::Healthy;
        taskENTER_CRITICAL(&mux_);
        for (int i = 0; i < count_; i++) {
            RegisteredTask& t = tasks_[i];
            if (!t.timeoutMs || t.exited) continue;
            if (!wdt_is_stale(nowMs, t.lastSeenMs, t.graceMs, t.timeoutMs)) continue;
            *nameOut = t.name;
            if (t.warned)
                verdict = Verdict::Reboot;
            else {
                t.warned = true;
                verdict  = Verdict::Warn;
            }
            break;
        }
        taskEXIT_CRITICAL(&mux_);
        return verdict;
    }

    // Free stack (bytes, high-water mark) of task `i`; false when it has
    // exited. Read under the lock: a task clears its handle in markExited()
    // before deleting itself, so a handle still set here names a live task
    // (reading it outside the lock could query a task freed in between).
    bool stackFreeBytes(int i, uint32_t& out) {
        bool live = false;
        taskENTER_CRITICAL(&mux_);
        if (i >= 0 && i < count_ && !tasks_[i].exited && tasks_[i].handle) {
            out = (uint32_t)uxTaskGetStackHighWaterMark(tasks_[i].handle) * sizeof(StackType_t);
            live = true;
        }
        taskEXIT_CRITICAL(&mux_);
        return live;
    }

    int count() const { return count_; }
    const RegisteredTask& get(int i) const { return tasks_[i]; }

    // Copy of a slot's immutable fields, taken under the lock: add() rewrites a
    // slot when a task restarts (Push, Status), so an unlocked read can pair a
    // name with another start's stack size.
    bool entryInfo(int i, char* nameOut, size_t nameLen, uint32_t& totalStack) {
        bool ok = false;
        taskENTER_CRITICAL(&mux_);
        if (i >= 0 && i < count_) {
            strlcpy(nameOut, tasks_[i].name, nameLen);
            totalStack = tasks_[i].totalStack;
            ok = true;
        }
        taskEXIT_CRITICAL(&mux_);
        return ok;
    }

private:
    RegisteredTask* findLocked(TaskHandle_t handle) {
        for (int i = 0; i < count_; i++)
            if (tasks_[i].handle == handle) return &tasks_[i];
        return nullptr;
    }

    RegisteredTask tasks_[kTaskRegistryMax] = {};
    int count_ = 0;
    portMUX_TYPE mux_ = portMUX_INITIALIZER_UNLOCKED;
};

inline void registerTask(const char* name, uint32_t totalStack, uint32_t watchdogTimeoutMs = 0) {
    TaskRegistry::getInstance().add(name, totalStack, watchdogTimeoutMs);
}

// ── watchdog helpers, called from inside the watched task ────────────────────

// One loop iteration completed.
inline void task_heartbeat() { TaskRegistry::getInstance().beat(); }

// A planned long sleep/wait of up to `ms` starts now.
inline void task_heartbeat_grace(uint32_t ms) { TaskRegistry::getInstance().extend(ms); }

// The caller is about to delete its own task.
inline void task_mark_exited() { TaskRegistry::getInstance().markExited(); }
