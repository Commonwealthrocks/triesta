// jobs.c
// last updated: 25/11/2026
#include "jobs.h"
#include "shell.h"
#include <errno.h>
#include <sys/ioctl.h>
#include <sys/wait.h>
static struct shell_job jobs_table__[MAX_JOBS];
static int next_job_id__ = 1;
void jobs__init(void)
{
    for (int i = 0; i < MAX_JOBS; i++)
    {
        jobs_table__[i].id_ = 0;
        jobs_table__[i].pid_ = 0;
        jobs_table__[i].cmd_[0] = '\0';
        jobs_table__[i].state_ = _job_empty;
        jobs_table__[i].exit_code_ = 0;
        jobs_table__[i].is_notified_ = false;
    }
    next_job_id__ = 1;
}
int jobs__add(int pid, const char *cmd)
{
    if (pid <= 0)
        return -err_inval;
    int slot = -1;
    for (int i = 0; i < MAX_JOBS; i++)
    {
        if (jobs_table__[i].state_ == _job_empty)
        {
            slot = i;
            break;
        }
    }
    if (slot == -1)
    {
        fprintf(stderr, "The maximum number of background jobs (%d) has been reached.\n\n", MAX_JOBS);
        return -err_again;
    }
    int jid = next_job_id__++;
    jobs_table__[slot].id_ = jid;
    jobs_table__[slot].pid_ = pid;
    strncpy(jobs_table__[slot].cmd_, cmd ? cmd : "", sizeof(jobs_table__[slot].cmd_) - 1);
    jobs_table__[slot].cmd_[sizeof(jobs_table__[slot].cmd_) - 1] = '\0';
    jobs_table__[slot].state_ = _job_running;
    jobs_table__[slot].exit_code_ = 0;
    jobs_table__[slot].is_notified_ = false;
    printf("[%d] %d\n", jid, pid);
    return jid;
}
static int jobs__decode_status(int status)
{
    if (WIFEXITED(status))
        return WEXITSTATUS(status);
    if (WIFSIGNALED(status))
        return 128 + WTERMSIG(status);
    return status;
}
void jobs__poll(void)
{
    int status = 0;
    int pid = 0;
    while ((pid = waitpid(-1, &status, WNOHANG)) > 0)
    {
        for (int i = 0; i < MAX_JOBS; i++)
        {
            if (jobs_table__[i].state_ == _job_running &&
                jobs_table__[i].pid_ == pid)
            {
                int code = jobs__decode_status(status);
                jobs_table__[i].state_ = _job_done;
                jobs_table__[i].exit_code_ = code;
                printf("[%d]+ done (%d)               %s\n", jobs_table__[i].id_, code, jobs_table__[i].cmd_);
                jobs_table__[i].state_ = _job_empty;
                break;
            }
        }
    }
    for (int i = 0; i < MAX_JOBS; i++)
    {
        if (jobs_table__[i].state_ == _job_running)
        {
            int err = kill(jobs_table__[i].pid_, 0);
            if (err == -3 || (err < 0 && errno == ESRCH))
            {
                int dead_status = 0;
                int r = waitpid(jobs_table__[i].pid_, &dead_status, WNOHANG);
                if (r > 0)
                    jobs_table__[i].exit_code_ = jobs__decode_status(dead_status);
                printf("[%d]+ done                  %s\n", jobs_table__[i].id_, jobs_table__[i].cmd_);
                jobs_table__[i].state_ = _job_empty;
            }
        }
    }
}
int jobs__list(void)
{
    int count = 0;
    for (int i = 0; i < MAX_JOBS; i++)
    {
        if (jobs_table__[i].state_ == _job_running)
        {
            printf("[%d]+ running                 %s &\n", jobs_table__[i].id_, jobs_table__[i].cmd_);
            count++;
        }
        else if (jobs_table__[i].state_ == _job_done)
        {
            printf("[%d]+ done (%d)               %s\n", jobs_table__[i].id_, jobs_table__[i].exit_code_, jobs_table__[i].cmd_);
            jobs_table__[i].state_ = _job_empty;
            count++;
        }
    }
    return count;
}
int jobs__wait(int job_id)
{
    if (job_id > 0)
    {
        for (int i = 0; i < MAX_JOBS; i++)
        {
            if (jobs_table__[i].id_ == job_id &&
                jobs_table__[i].state_ == _job_running)
            {
                int status = 0;
                waitpid(jobs_table__[i].pid_, &status, 0);
                int code = jobs__decode_status(status);
                jobs_table__[i].exit_code_ = code;
                printf("[%d]+ done (%d)               %s\n", jobs_table__[i].id_, code, jobs_table__[i].cmd_);
                jobs_table__[i].state_ = _job_empty;
                return code;
            }
        }
        fprintf(stderr, "wait: %%%d: no such job.\n\n", job_id);
        return -err_srch;
    }
    int wait_count = 0;
    for (int i = 0; i < MAX_JOBS; i++)
    {
        if (jobs_table__[i].state_ == _job_running)
        {
            int status = 0;
            waitpid(jobs_table__[i].pid_, &status, 0);
            int code = jobs__decode_status(status);
            jobs_table__[i].exit_code_ = code;
            printf("[%d]+ done (%d)               %s\n", jobs_table__[i].id_, code, jobs_table__[i].cmd_);
            jobs_table__[i].state_ = _job_empty;
            wait_count++;
        }
    }
    return wait_count;
}
int jobs__fg(int job_id)
{
    int slot = -1;
    if (job_id > 0)
    {
        for (int i = 0; i < MAX_JOBS; i++)
        {
            if (jobs_table__[i].id_ == job_id &&
                jobs_table__[i].state_ == _job_running)
            {
                slot = i;
                break;
            }
        }
    }
    else
    {
        for (int i = MAX_JOBS - 1; i >= 0; i--)
        {
            if (jobs_table__[i].state_ == _job_running)
            {
                slot = i;
                break;
            }
        }
    }
    if (slot == -1)
    {
        fprintf(stderr, "fg: %s.\n\n", job_id > 0 ? "no such job" : "no current job");
        return -err_srch;
    }
    printf("%s\n", jobs_table__[slot].cmd_);
    int target_pid = jobs_table__[slot].pid_;
    ioctl(0, TIOCSPGRP, &target_pid);
    int status = 0;
    waitpid(target_pid, &status, 0);
    int self_pgrp = getpgrp();
    ioctl(0, TIOCSPGRP, &self_pgrp);
    jobs_table__[slot].state_ = _job_empty;
    return jobs__decode_status(status);
}
int jobs__resolve_pid(const char *spec)
{
    if (!spec || !*spec)
        return -err_inval;
    if (spec[0] == '%')
    {
        int jid = atoi(spec + 1);
        for (int i = 0; i < MAX_JOBS; i++)
        {
            if (jobs_table__[i].id_ == jid &&
                jobs_table__[i].state_ != _job_empty)
                return jobs_table__[i].pid_;
        }
        return -err_srch;
    }
    return atoi(spec);
}

// end