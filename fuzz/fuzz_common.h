// fuzz_common.h
// last updated: 28/11/2026
#pragma once
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
static unsigned long long fz_iters__ = 0;
static unsigned long long fz_report_every__ = 500000ULL;
static unsigned long long fz_start_ns__ = 0;
static size_t fz_max_len__ = 0;
static const char *fz_target_name__ = "fuzz";
static volatile sig_atomic_t fz_stop_sig__ = 0;
static int fz_atexit_done__ = 0;
static unsigned long long fz_now_ns(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (unsigned long long)ts.tv_sec * 1000000000ULL + (unsigned long long)ts.tv_nsec;
}
static void fz_emit_summary(const char *tag)
{
    if (fz_atexit_done__ || fz_start_ns__ == 0)
        return;
    fz_atexit_done__ = 1;
    unsigned long long dt_ns = fz_now_ns() - fz_start_ns__;
    double secs = (double)dt_ns / 1e9;
    double rate_k = (secs > 0.0001) ? ((double)fz_iters__ / secs / 1000.0) : 0.0;
    printf("fuzz: %-12s done=%9llu  rate=%6.1fk/s  elapsed=%6.2fs  max_len=%4zu  [%s]\n",
           fz_target_name__, fz_iters__, rate_k, secs, fz_max_len__, tag);
    fflush(stdout);
}
static void fz_on_atexit(void)
{
    fz_emit_summary(fz_stop_sig__ ? "STOP" : "PASS");
}
static void fz_on_signal(int sig)
{
    fz_stop_sig__ = sig;
    fz_emit_summary("STOP");
    _Exit(0);
}
static void fz_tick(const char *target_name, size_t input_len)
{
    if (fz_start_ns__ == 0)
    {
        const char *env_name = getenv("FUZZ_TARGET");
        const char *env_every = getenv("FUZZ_REPORT_EVERY");
        fz_target_name__ = (env_name && env_name[0]) ? env_name : target_name;
        if (env_every && env_every[0])
        {
            unsigned long long v = strtoull(env_every, NULL, 10);
            if (v > 0)
                fz_report_every__ = v;
        }
        fz_start_ns__ = fz_now_ns();
        setvbuf(stdout, NULL, _IOLBF, 0);
        atexit(fz_on_atexit);
        struct sigaction sa;
        sa.sa_handler = fz_on_signal;
        sigemptyset(&sa.sa_mask);
        sa.sa_flags = 0;
        sigaction(SIGTERM, &sa, NULL);
        sigaction(SIGINT, &sa, NULL);
    }
    if (input_len > fz_max_len__)
        fz_max_len__ = input_len;
    fz_iters__++;
    if ((fz_iters__ % fz_report_every__) == 0ULL)
    {
        unsigned long long dt_ns = fz_now_ns() - fz_start_ns__;
        double secs = (double)dt_ns / 1e9;
        double rate_k = (secs > 0.0001) ? ((double)fz_iters__ / secs / 1000.0) : 0.0;
        printf("fuzz: %-12s iters=%8llu  rate=%6.1fk/s  elapsed=%6.2fs  max_len=%4zu  status=ok\n", fz_target_name__, fz_iters__, rate_k, secs, fz_max_len__);
        fflush(stdout);
    }
}

// end