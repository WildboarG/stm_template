#include "scheduler.h"
#include <stddef.h>

typedef struct
{
    uint32_t period_ticks;
    uint32_t elapsed_ticks;
    volatile uint8_t pending;
} Scheduler_TaskState;

static Scheduler_TaskState s_tasks[SCHEDULER_MAX_TASKS];
static uint32_t s_task_count;
static volatile uint32_t s_missed_count;
static volatile bool s_initialized;
static Scheduler_CriticalSection s_critical_section;

Scheduler_Status Scheduler_Init(const Scheduler_TaskConfig *configs,
                                uint32_t task_count,
                                Scheduler_CriticalSection critical_section)
{
    uint32_t i;

    if ((configs == NULL) ||
        (task_count == 0U) ||
        (critical_section.enter == NULL) ||
        (critical_section.exit == NULL)) {
        return SCHEDULER_STATUS_INVALID_ARGUMENT;
    }

    if (task_count > SCHEDULER_MAX_TASKS) {
        return SCHEDULER_STATUS_TOO_MANY_TASKS;
    }

    for (i = 0U; i < task_count; i++) {
        if (configs[i].period_ticks == 0U) {
            return SCHEDULER_STATUS_INVALID_ARGUMENT;
        }
    }

    s_initialized = false;
    s_task_count = task_count;
    s_missed_count = 0U;
    s_critical_section = critical_section;

    for (i = 0U; i < SCHEDULER_MAX_TASKS; i++) {
        if (i < task_count) {
            s_tasks[i].period_ticks = configs[i].period_ticks;
        } else {
            s_tasks[i].period_ticks = 0U;
        }
        s_tasks[i].elapsed_ticks = 0U;
        s_tasks[i].pending = 0U;
    }

    s_initialized = true;
    return SCHEDULER_STATUS_OK;
}

void Scheduler_OnBaseTick(void)
{
    uint32_t i;

    if (!s_initialized) {
        return;
    }

    for (i = 0U; i < s_task_count; i++) {
        Scheduler_TaskState *task = &s_tasks[i];

        task->elapsed_ticks++;
        if (task->elapsed_ticks >= task->period_ticks) {
            task->elapsed_ticks = 0U;

            if (task->pending < SCHEDULER_MAX_PENDING) {
                task->pending++;
            } else if (s_missed_count < UINT32_MAX) {
                s_missed_count++;
            }
        }
    }
}

bool Scheduler_Take(Scheduler_TaskId task_id)
{
    uint32_t state;
    bool taken = false;

    if (!s_initialized || (task_id >= s_task_count)) {
        return false;
    }

    state = s_critical_section.enter(s_critical_section.context);
    if (s_tasks[task_id].pending > 0U) {
        s_tasks[task_id].pending--;
        taken = true;
    }
    s_critical_section.exit(s_critical_section.context, state);

    return taken;
}

uint32_t Scheduler_GetMissedCount(void)
{
    uint32_t state;
    uint32_t count;

    if (!s_initialized) {
        return 0U;
    }

    state = s_critical_section.enter(s_critical_section.context);
    count = s_missed_count;
    s_critical_section.exit(s_critical_section.context, state);

    return count;
}
