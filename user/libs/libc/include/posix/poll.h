// poll.h
// last updated: 17/11/2026
#pragma once
#include "../../../../krnl/posix/poll.h"
int poll(struct pollfd *fds, nfds_t nfds, int timeout);

// end