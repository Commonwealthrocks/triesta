// jobs.h
// last updated: 17/11/2026
#pragma once
#include <triesta_types.h>
#define MAX_JOBS 32
enum job_state
{
    _job_empty = 0,
    _job_running = 1,
    _job_done = 2,
    _job_stopped = 3
};
struct shell_job
{
    int id_;
    int pid_;
    char cmd_[128];
    int state_;
    int exit_code_;
    bool is_notified_;
};
void jobs__init(void);
int jobs__add(int pid, const char *cmd);
void jobs__poll(void);
int jobs__list(void);
int jobs__wait(int job_id);
int jobs__fg(int job_id);
int jobs__resolve_pid(const char *spec);

// end