// jobs.c
// last updated: 27/12/2026
#include "jobs.h"
#include "shell.h"
#include <errno.h>
#include <signal.h>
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
        jobs_table__[i].stop_sig_ = 0;
        jobs_table__[i].is_notified_ = false;
        jobs_table__[i].has_saved_term_ = false;
    }
    next_job_id__ = 1;
}
static int jobs__insert(int pid, const char *cmd, int init_state)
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
    jobs_table__[slot].has_saved_term_ = false;
    if (init_state == _job_stopped && isatty(0))
    {
        if (tcgetattr(0, &jobs_table__[slot].saved_term_) == 0)
            jobs_table__[slot].has_saved_term_ = true;
    }
    strncpy(jobs_table__[slot].cmd_, cmd ? cmd : "", sizeof(jobs_table__[slot].cmd_) - 1);
    jobs_table__[slot].cmd_[sizeof(jobs_table__[slot].cmd_) - 1] = '\0';
    jobs_table__[slot].state_ = init_state;
    jobs_table__[slot].exit_code_ = 0;
    jobs_table__[slot].stop_sig_ = (init_state == _job_stopped) ? SIGTSTP : 0;
    jobs_table__[slot].is_notified_ = false;
    return jid;
}
static const char *jobs__sig_name(int sig)
{
    switch (sig)
    {
    case SIGSTOP:
        return "SIGSTOP";
    case SIGTSTP:
        return "SIGTSTP";
    case SIGTTIN:
        return "SIGTTIN";
    case SIGTTOU:
        return "SIGTTOU";
    default:
        return NULL;
    }
}
static void jobs__fmt_stop_label(int sig, char *out, usize cap)
{
    const char *sname = jobs__sig_name(sig);
    if (sname)
        snprintf(out, cap, "stopped (%s)", sname);
    else if (sig > 0)
        snprintf(out, cap, "stopped (%d)", sig);
    else
        snprintf(out, cap, "stopped");
}
int jobs__add(int pid, const char *cmd)
{
    int jid = jobs__insert(pid, cmd, _job_running);
    if (jid > 0)
    {
        shell_last_bg_pid__ = pid;
        printf("[%d] %d\n", jid, pid);
    }
    return jid;
}
int jobs__add_stopped(int pid, const char *cmd)
{
    int jid = jobs__insert(pid, cmd, _job_stopped);
    if (jid > 0)
        printf("\n[%d]+ stopped (SIGTSTP)     %s\n", jid, cmd ? cmd : "");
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
void jobs__poll_ex(bool is_quiet)
{
    int status = 0;
    int pid = 0;
    while ((pid = waitpid(-1, &status, WNOHANG | WUNTRACED | WCONTINUED)) > 0)
    {
        for (int i = 0; i < MAX_JOBS; i++)
        {
            if ((jobs_table__[i].state_ == _job_running ||
                 jobs_table__[i].state_ == _job_stopped) &&
                jobs_table__[i].pid_ == pid)
            {
                if (WIFSTOPPED(status))
                {
                    jobs_table__[i].state_ = _job_stopped;
                    jobs_table__[i].stop_sig_ = WSTOPSIG(status);
                    if (!is_quiet)
                    {
                        char lbl[32];
                        jobs__fmt_stop_label(jobs_table__[i].stop_sig_, lbl, sizeof(lbl));
                        printf("[%d]+ %-22s %s\n", jobs_table__[i].id_, lbl, jobs_table__[i].cmd_);
                    }
                }
                else if (WIFCONTINUED(status))
                {
                    jobs_table__[i].state_ = _job_running;
                    jobs_table__[i].stop_sig_ = 0;
                }
                else
                {
                    int code = jobs__decode_status(status);
                    jobs_table__[i].state_ = _job_done;
                    jobs_table__[i].exit_code_ = code;
                    if (!is_quiet)
                    {
                        printf("[%d]+ done (%d)               %s\n", jobs_table__[i].id_, code, jobs_table__[i].cmd_);
                        jobs_table__[i].state_ = _job_empty;
                    }
                }
                break;
            }
        }
    }
    for (int i = 0; i < MAX_JOBS; i++)
    {
        if (jobs_table__[i].state_ == _job_running ||
            jobs_table__[i].state_ == _job_stopped)
        {
            int err = kill(jobs_table__[i].pid_, 0);
            if (err == -3 || (err < 0 && errno == ESRCH))
            {
                int dead_status = 0;
                int r = waitpid(jobs_table__[i].pid_, &dead_status, WNOHANG);
                if (r > 0)
                    jobs_table__[i].exit_code_ = jobs__decode_status(dead_status);
                jobs_table__[i].state_ = _job_done;
                if (!is_quiet)
                {
                    printf("[%d]+ done                  %s\n", jobs_table__[i].id_, jobs_table__[i].cmd_);
                    jobs_table__[i].state_ = _job_empty;
                }
            }
        }
    }
}
void jobs__poll(void)
{
    jobs__poll_ex(false);
}
int jobs__list_ex(int flags)
{
    int count = 0;
    bool is_long = (flags & JOBS_FLAG_LONG) != 0;
    bool is_pids = (flags & JOBS_FLAG_PIDS) != 0;
    bool is_run_only = (flags & JOBS_FLAG_RUNNING) != 0;
    bool is_stop_only = (flags & JOBS_FLAG_STOPPED) != 0;
    for (int i = 0; i < MAX_JOBS; i++)
    {
        int st = jobs_table__[i].state_;
        if (st == _job_empty)
            continue;
        if (is_run_only && !is_stop_only && st != _job_running)
            continue;
        if (is_stop_only && !is_run_only && st != _job_stopped)
            continue;
        if (is_pids)
        {
            printf("%d\n", jobs_table__[i].pid_);
            if (st == _job_done)
                jobs_table__[i].state_ = _job_empty;
            count++;
            continue;
        }
        char lbl[32];
        if (st == _job_running)
            snprintf(lbl, sizeof(lbl), "running");
        else if (st == _job_stopped)
            jobs__fmt_stop_label(jobs_table__[i].stop_sig_, lbl, sizeof(lbl));
        else
            snprintf(lbl, sizeof(lbl), "done (%d)", jobs_table__[i].exit_code_);
        if (is_long)
        {
            int pg = getpgid(jobs_table__[i].pid_);
            if (pg <= 0)
                pg = jobs_table__[i].pid_;
            printf("[%d]+ %-6d (pgid %-5d) %-20s %s%s\n",
                   jobs_table__[i].id_, jobs_table__[i].pid_, pg, lbl,
                   jobs_table__[i].cmd_, (st == _job_running) ? " &" : "");
        }
        else
        {
            printf("[%d]+ %-22s %s%s\n",
                   jobs_table__[i].id_, lbl,
                   jobs_table__[i].cmd_, (st == _job_running) ? " &" : "");
        }
        if (st == _job_done)
            jobs_table__[i].state_ = _job_empty;
        count++;
    }
    return count;
}
int jobs__list(void)
{
    return jobs__list_ex(0);
}
int jobs__wait(int job_id)
{
    if (job_id > 0)
    {
        for (int i = 0; i < MAX_JOBS; i++)
        {
            if ((jobs_table__[i].id_ == job_id || jobs_table__[i].pid_ == job_id) &&
                (jobs_table__[i].state_ == _job_running || jobs_table__[i].state_ == _job_stopped))
            {
                int status = 0;
                int wr = -1;
                for (;;)
                {
                    wr = waitpid(jobs_table__[i].pid_, &status, 0);
                    if (wr < 0 && errno == EINTR)
                        continue;
                    break;
                }
                int code = (wr > 0) ? jobs__decode_status(status) : 127;
                jobs_table__[i].exit_code_ = code;
                printf("[%d]+ done (%d)               %s\n", jobs_table__[i].id_, code, jobs_table__[i].cmd_);
                jobs_table__[i].state_ = _job_empty;
                return code;
            }
        }
        int status = 0;
        int wr = -1;
        for (;;)
        {
            wr = waitpid(job_id, &status, 0);
            if (wr < 0 && errno == EINTR)
                continue;
            break;
        }
        if (wr > 0)
            return jobs__decode_status(status);
        fprintf(stderr, "wait: %d: no such job.\n\n", job_id);
        return 127;
    }
    for (int i = 0; i < MAX_JOBS; i++)
    {
        if (jobs_table__[i].state_ == _job_running)
        {
            int status = 0;
            int wr = -1;
            for (;;)
            {
                wr = waitpid(jobs_table__[i].pid_, &status, 0);
                if (wr < 0 && errno == EINTR)
                    continue;
                break;
            }
            int code = (wr > 0) ? jobs__decode_status(status) : 0;
            jobs_table__[i].exit_code_ = code;
            printf("[%d]+ done (%d)               %s\n", jobs_table__[i].id_, code, jobs_table__[i].cmd_);
            jobs_table__[i].state_ = _job_empty;
        }
    }
    return 0;
}
static int jobs__find_slot(int id_or_pid, int want_state_a, int want_state_b)
{
    if (id_or_pid > 0)
    {
        for (int i = 0; i < MAX_JOBS; i++)
        {
            int st = jobs_table__[i].state_;
            if ((st == want_state_a || st == want_state_b) &&
                (jobs_table__[i].id_ == id_or_pid || jobs_table__[i].pid_ == id_or_pid))
                return i;
        }
        return -1;
    }
    for (int i = MAX_JOBS - 1; i >= 0; i--)
    {
        if (jobs_table__[i].state_ == want_state_a)
            return i;
    }
    if (want_state_b != want_state_a)
    {
        for (int i = MAX_JOBS - 1; i >= 0; i--)
        {
            if (jobs_table__[i].state_ == want_state_b)
                return i;
        }
    }
    return -1;
}
int jobs__fg(int job_id)
{
    int slot = jobs__find_slot(job_id, _job_stopped, _job_running);
    if (slot == -1)
    {
        fprintf(stderr, "fg: %s.\n\n", job_id > 0 ? "no such job" : "no current job");
        return -err_srch;
    }
    printf("%s\n", jobs_table__[slot].cmd_);
    int target_pid = jobs_table__[slot].pid_;
    int self_pgrp = getpgrp();
    if (isatty(0))
    {
        if (jobs_table__[slot].has_saved_term_)
            tcsetattr(0, TCSADRAIN, &jobs_table__[slot].saved_term_);
        tcsetpgrp(0, target_pid);
    }
    if (jobs_table__[slot].state_ == _job_stopped)
    {
        jobs_table__[slot].state_ = _job_running;
        if (kill(-target_pid, SIGCONT) < 0)
            kill(target_pid, SIGCONT);
    }
    int status = 0;
    int wr = -1;
    for (;;)
    {
        wr = waitpid(target_pid, &status, WUNTRACED);
        if (wr < 0 && errno == EINTR)
            continue;
        break;
    }
    if (wr > 0 && WIFSTOPPED(status) && isatty(0))
    {
        if (tcgetattr(0, &jobs_table__[slot].saved_term_) == 0)
            jobs_table__[slot].has_saved_term_ = true;
    }
    if (isatty(0) && self_pgrp > 0)
        tcsetpgrp(0, self_pgrp);
    if (wr < 0)
    {
        jobs_table__[slot].state_ = _job_empty;
        return 1;
    }
    if (WIFSTOPPED(status))
    {
        jobs_table__[slot].state_ = _job_stopped;
        jobs_table__[slot].stop_sig_ = WSTOPSIG(status);
        char lbl[32];
        jobs__fmt_stop_label(jobs_table__[slot].stop_sig_, lbl, sizeof(lbl));
        printf("\n[%d]+ %-22s %s\n", jobs_table__[slot].id_, lbl, jobs_table__[slot].cmd_);
        return 128 + WSTOPSIG(status);
    }
    jobs_table__[slot].state_ = _job_empty;
    return jobs__decode_status(status);
}
int jobs__bg(int job_id)
{
    int slot = jobs__find_slot(job_id, _job_stopped, _job_running);
    if (slot == -1)
    {
        fprintf(stderr, "bg: %s.\n\n", job_id > 0 ? "no such job" : "no current job");
        return -err_srch;
    }
    if (jobs_table__[slot].state_ == _job_running)
    {
        printf("[%d]+ %s &\n", jobs_table__[slot].id_, jobs_table__[slot].cmd_);
        return 0;
    }
    int target_pid = jobs_table__[slot].pid_;
    jobs_table__[slot].state_ = _job_running;
    if (kill(-target_pid, SIGCONT) < 0)
        kill(target_pid, SIGCONT);
    printf("[%d]+ %s &\n", jobs_table__[slot].id_, jobs_table__[slot].cmd_);
    return 0;
}
int jobs__resolve_pid(const char *spec)
{
    if (!spec || !*spec)
        return -err_inval;
    if (spec[0] == '%')
    {
        if (spec[1] == '\0' || spec[1] == '+' || spec[1] == '%')
        {
            int slot = jobs__find_slot(0, _job_stopped, _job_running);
            return (slot >= 0) ? jobs_table__[slot].pid_ : -err_srch;
        }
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
void jobs__hup_stopped(void)
{
    for (int i = 0; i < MAX_JOBS; i++)
    {
        if (jobs_table__[i].state_ == _job_stopped && jobs_table__[i].pid_ > 1)
        {
            int pg = jobs_table__[i].pid_;
            if (kill(-pg, SIGHUP) < 0)
                kill(pg, SIGHUP);
            if (kill(-pg, SIGCONT) < 0)
                kill(pg, SIGCONT);
        }
    }
}

// end