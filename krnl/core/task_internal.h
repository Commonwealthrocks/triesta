// task_internal.h
// last updated: 17/11/2026
#pragma once
#include "core/task.h"
#include "core/lock.h"
extern volatile int is_sched_ready__;
extern smp_spinlock_t global_task_lock__;

// end