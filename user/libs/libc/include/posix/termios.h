// termios.h
// last updated: 17/11/2026
#pragma once
#include "../../../../krnl/posix/termios.h"
int tcgetattr(int fd, struct termios *termios_p);
int tcsetattr(int fd, int optional_actions, const struct termios *termios_p);

// end