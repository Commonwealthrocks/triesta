// signal.h
// last updated: 17/11/2026
#pragma once
#include "../../../../krnl/posix/signal.h"
int kill(int pid, int sig);
sighandler_t signal(int signum, sighandler_t handler);

// end