// telnetd.h
// last updated: 22/12/2026
#pragma once
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/syscall.h>
#include <termios.h>
#include <triesta_types.h>
#include <unistd.h>
// RFC 854 telnet protocol commands
#define TELNET_SE   240
#define TELNET_NOP  241
#define TELNET_DM   242
#define TELNET_BRK  243
#define TELNET_IP   244
#define TELNET_AO   245
#define TELNET_AYT  246
#define TELNET_EC   247
#define TELNET_EL   248
#define TELNET_GA   249
#define TELNET_SB   250
#define TELNET_WILL 251
#define TELNET_WONT 252
#define TELNET_DO   253
#define TELNET_DONT 254
#define TELNET_IAC  255
// RFC 855+ telnet option codes
#define TELOPT_ECHO  1
#define TELOPT_SGA   3
#define TELOPT_TTYPE 24
#define TELOPT_NAWS  31
#define TELNET_DEFAULT_PORT 23
#define TELNET_MAX_LINE     1024
#define TELNET_MAX_CLIENTS  16
#define TELNET_AUTH_TMO_MS  30000
extern struct winsize session_ws__;
void telnet__send_iac(int sock, u8 cmd, u8 opt);
void telnet__init_session(int sock);
int telnet__send(int sock, const void *buf, int len);
int telnet__send_str(int sock, const char *str);
int telnet__read_char(int sock);
int telnet__read_line(int sock, char *out_buf, int max_len, bool is_echo);
int telnet__auth(int sock, char *out_username, int max_len, int *out_uid);
void telnet__run_session(int client_sock, const char *username, int uid);
int telnet__server_run(int port);

// end