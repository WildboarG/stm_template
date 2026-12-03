#ifndef REUSABLE_SCHEDULER_H
#define REUSABLE_SCHEDULER_H

#include <stdbool.h>
#include <stdint.h>

#ifndef SCHEDULER_MAX_TASKS
#define SCHEDULER_MAX_TASKS 8U
#endif

#define SCHEDULER_MAX_PENDING 255U

typedef uint32_t Scheduler_TaskId;

typedef struct
{
    uint32_t period_ticks;
} Scheduler_TaskConfig;

typedef struct
{
    void *context;
    uint32_t (*enter)(void *context);
    void (*exit)(void *context, uint32_t state);
} Scheduler_CriticalSection;

typedef enum
{
    SCHEDULER_STATUS_OK = 0,
    SCHEDULER_STATUS_INVALID_ARGUMENT,
    SCHEDULER_STATUS_TOO_MANY_TASKS
} Scheduler_Status;

/**
 * Configure periodic jobs before enabling the hardware tick interrupt.
 * Task IDs are their zero-based indexes in configs.
 */
Scheduler_Status Scheduler_Init(const Scheduler_TaskConfig *configs,
                                uint32_t task_count,
                                Scheduler_CriticalSection critical_section);

/**
 * Call once from the base-tick interrupt. Keep this function short:
 * it only updates counters and must not run application work.
 */
void Scheduler_OnBaseTick(void);

/**
 * Atomically consume one pending occurrence for task_id.
 * Returns true when the caller should run that task once.
 */
bool Scheduler_Take(Scheduler_TaskId task_id);

/**
 * Return the number of due occurrences dropped because a task's pending
 * counter was full. The count saturates at UINT32_MAX.
 */
uint32_t Scheduler_GetMissedCount(void);

#endif
