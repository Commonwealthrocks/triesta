// jobs.h
// last updated: 27/12/2026
#pragma once
#include <termios.h>
#include <triesta_types.h>
#define MAX_JOBS 256
#define JOBS_FLAG_LONG 1
#define JOBS_FLAG_PIDS 2
#define JOBS_FLAG_RUNNING 4
#define JOBS_FLAG_STOPPED 8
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
    char cmd_[256];
    int state_;
    int exit_code_;
    int stop_sig_;
    bool is_notified_;
    bool has_saved_term_;
    struct termios saved_term_;
};
void jobs__init(void);
int jobs__add(int pid, const char *cmd);
int jobs__add_stopped(int pid, const char *cmd);
void jobs__poll(void);
void jobs__poll_ex(bool is_quiet);
int jobs__list(void);
int jobs__list_ex(int flags);
int jobs__wait(int job_id);
int jobs__fg(int job_id);
int jobs__bg(int job_id);
int jobs__resolve_pid(const char *spec);
void jobs__hup_stopped(void);

// end