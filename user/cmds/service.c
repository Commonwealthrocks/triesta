// service.c
// last updated: 26/12/2026
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/syscall.h>
#include <triesta_types.h>
#include <unistd.h>
#include "cmd_common.h"
#define ASI_STATUS_FILE "/System/Runtime/services.status"
#define ASI_STATUS_FALLBACK "/System/Configuration/services.status"
#define ASI_IPC_CTRL "/System/IPC/asi.ctrl"
#define ASI_IPC_REPLY_FMT "/System/IPC/asi.reply.%d"
#define SVC_MAX_LIST 128
struct svc_info
{
    char name_[32];
    char status_[16];
    int pid_;
    int restart_;
    bool is_enabled_;
    char type_[16];
    char user_[32];
    char desc_[128];
    char cmd_[1024];
};
static int fetch_term_width(void)
{
    struct winsize ws;
    if (ioctl(1, TIOCGWINSZ, &ws) == 0 && ws.ws_col > 0)
        return ws.ws_col;
    if (ioctl(0, TIOCGWINSZ, &ws) == 0 && ws.ws_col > 0)
        return ws.ws_col;
    char *cols = getenv("COLUMNS");
    if (cols)
    {
        int c = atoi(cols);
        if (c > 20)
            return c;
    }
    return 80;
}
static void parse_status_line(char *line, struct svc_info *out_svc)
{
    memset(out_svc, 0, sizeof(*out_svc));
    out_svc->pid_ = -1;
    char *cursor = line;
    while (cursor && *cursor)
    {
        char *pipe = strchr(cursor, '|');
        char *token = cursor;
        if (pipe)
        {
            *pipe = '\0';
            cursor = pipe + 1;
        }
        else
            cursor = NULL;
        if (strncmp(token, "NAME=", 5) == 0)
            strncpy(out_svc->name_, token + 5, 31);
        else if (strncmp(token, "STATUS=", 7) == 0)
            strncpy(out_svc->status_, token + 7, 15);
        else if (strncmp(token, "PID=", 4) == 0)
            out_svc->pid_ = atoi(token + 4);
        else if (strncmp(token, "RESTART=", 8) == 0)
            out_svc->restart_ = atoi(token + 8);
        else if (strncmp(token, "ENABLED=", 8) == 0)
            out_svc->is_enabled_ = (atoi(token + 8) != 0);
        else if (strncmp(token, "TYPE=", 5) == 0)
            strncpy(out_svc->type_, token + 5, 15);
        else if (strncmp(token, "USER=", 5) == 0)
            strncpy(out_svc->user_, token + 5, 31);
        else if (strncmp(token, "DESC=", 5) == 0)
            snprintf(out_svc->desc_, sizeof(out_svc->desc_), "%s", token + 5);
        else if (strncmp(token, "CMD=", 4) == 0)
            snprintf(out_svc->cmd_, sizeof(out_svc->cmd_), "%s", token + 4);
    }
}
static int parse_status_file(struct svc_info *out_svcs, int max_svcs)
{
    errno = 0;
    int fd = open(ASI_STATUS_FILE, O_RDONLY);
    if (fd < 0)
        fd = open(ASI_STATUS_FALLBACK, O_RDONLY);
    if (fd < 0)
        return -(errno ? errno : err_acces);
    char line[2048];
    int pos = 0;
    char ch = 0;
    int count = 0;
    while (read(fd, &ch, 1) == 1 && count < max_svcs)
    {
        if (ch == '\r')
            continue;
        if (ch == '\n')
        {
            line[pos] = '\0';
            pos = 0;
            if (strncmp(line, "NAME=", 5) == 0)
            {
                parse_status_line(line, &out_svcs[count]);
                count++;
            }
        }
        else if (pos + 1 < (int)sizeof(line))
            line[pos++] = ch;
    }
    close(fd);
    return count;
}
static void print_usage(void)
{
    static const char *const usage[] = {
        "service <command> [args]",
        "service [service_name] <action>"};
    static const struct cmd_opt_doc opts[] = {
        {"list, status", "list all system services"},
        {"check", "validate /System/Configuration/asi.ini"},
        {"reload", "validate and reload /System/Configuration/asi.ini"},
        {"shutdown", "gracefully stop all running services"},
        {"posix check|reload|restart|status", "validate, reload, or inspect posix.ini policy"},
        {"tz reload", "validate and reload /System/Configuration/timezone.conf"},
        {"<service> status|start|stop", "query or control a service at runtime"},
        {"<service> restart", "restart a running service"},
        {"<service> enable|disable", "enable or disable service in asi.ini"},
        {"help, -h, --help", "display this help and exit"}};
    static const struct cmd_help_spec spec = {"service", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
    cmd__print_help(&spec);
}
static int send_asi_cmd(const char *cmd, char *out_reply, usize reply_cap)
{
    if (getuid() != 0)
    {
        cmd__err("service", "operation requires root privileges");
        return -err_perm;
    }
    char local_reply[256];
    char *rbuf = (out_reply && reply_cap > 0) ? out_reply : local_reply;
    usize rcap = (out_reply && reply_cap > 0) ? reply_cap : sizeof(local_reply);
    rbuf[0] = '\0';
    int my_pid = getpid();
    char reply_path[96];
    snprintf(reply_path, sizeof(reply_path), ASI_IPC_REPLY_FMT, my_pid);
    unlink(reply_path);
    int fd = open(ASI_IPC_CTRL, O_WRONLY | O_CREAT | O_APPEND, 0600);
    if (fd < 0)
    {
        cmd__err("service", "failed to open IPC channel (%s)", ASI_IPC_CTRL);
        return -err_io;
    }
    char msg[1024];
    int mlen = snprintf(msg, sizeof(msg), "%d:%s\n", my_pid, cmd);
    if (mlen <= 0 || mlen >= (int)sizeof(msg))
    {
        close(fd);
        return -err_inval;
    }
    ssize_t wr = write(fd, msg, (usize)mlen);
    close(fd);
    if (wr != mlen)
        return -err_io;
    kill(1, SIGHUP);
    for (int i = 0; i < 100; i++)
    {
        usleep(20000);
        int rfd = open(reply_path, O_RDONLY);
        if (rfd >= 0)
        {
            int rn = read(rfd, rbuf, (int)rcap - 1);
            close(rfd);
            if (rn > 0)
            {
                rbuf[rn] = '\0';
                unlink(reply_path);
                return 0;
            }
        }
    }
    cmd__err("service", "timed out waiting for ASI response");
    return -err_timedout;
}
static int handle_posix_subcmd(const char *sub)
{
    if (!sub)
        sub = "status";
    int op = 0;
    if (strcmp(sub, "status") == 0)
        op = POSIX_CTRL_STATUS;
    else if (strcmp(sub, "check") == 0)
        op = POSIX_CTRL_CHECK;
    else if (strcmp(sub, "reload") == 0 || strcmp(sub, "restart") == 0)
        op = POSIX_CTRL_RELOAD;
    else
    {
        cmd__err("service", "unknown POSIX subcommand '%s' (expected check|reload|restart|status)", sub);
        return 1;
    }
    if (op != POSIX_CTRL_STATUS && getuid() != 0)
    {
        cmd__err("service", "operation requires root privileges");
        return 1;
    }
    struct sys_posix_ctrl_res res;
    memset(&res, 0, sizeof(res));
    res.size_ = sizeof(res);
    long long rc = syscall3(SYS_POSIX_CTRL, (long long)op, (long long)&res, 0);
    if (rc < 0)
    {
        cmd__err("service", "POSIX %s failed (%d)", sub, (int)(-rc));
        return 1;
    }
    if (op == POSIX_CTRL_STATUS)
    {
        cmd__info("service", "POSIX subsystem %s (allow_unprivileged=%u, require_hash=%u, rules=%u, tz=%d)", res.enabled_ ? "enabled" : "disabled", res.allow_unpriv_, res.req_hash_, res.rule_cnt_, res.tz_offset_);
        return 0;
    }
    if (!res.ok_)
    {
        if (op == POSIX_CTRL_RELOAD)
        {
            if (res.err_line_ > 0)
                cmd__err_line("service", "posix.ini:%d: %s", res.err_line_, res.err_msg_);
            else
                cmd__err_line("service", "posix.ini: %s", res.err_msg_[0] ? res.err_msg_ : "invalid configuration");
            cmd__info("service", "active posix.ini policy kept unchanged");
        }
        else
        {
            if (res.err_line_ > 0)
                cmd__err("service", "posix.ini:%d: %s", res.err_line_, res.err_msg_);
            else
                cmd__err("service", "posix.ini: %s", res.err_msg_[0] ? res.err_msg_ : "invalid configuration");
        }
        return 1;
    }
    if (op == POSIX_CTRL_CHECK)
        cmd__info("service", "posix.ini syntax OK (%u omission_zone rules, allow_unprivileged=%u, require_hash=%u)", res.rule_cnt_, res.allow_unpriv_, res.req_hash_);
    else
        cmd__info("service", "posix.ini reloaded (%u omission_zone rules, allow_unprivileged=%u, require_hash=%u)", res.rule_cnt_, res.allow_unpriv_, res.req_hash_);
    return 0;
}
static int handle_tz_reload(void)
{
    if (getuid() != 0)
    {
        cmd__err("service", "operation requires root privileges");
        return 1;
    }
    struct sys_posix_ctrl_res res;
    memset(&res, 0, sizeof(res));
    res.size_ = sizeof(res);
    long long rc = syscall3(SYS_POSIX_CTRL, POSIX_CTRL_TZ_RELOAD, (long long)&res, 0);
    if (rc < 0)
    {
        cmd__err("service", "timezone reload failed (%d)", (int)(-rc));
        return 1;
    }
    if (!res.ok_)
    {
        if (res.err_line_ > 0)
            cmd__err("service", "timezone.conf:%d: %s", res.err_line_, res.err_msg_);
        else
            cmd__err("service", "timezone.conf: %s", res.err_msg_);
        return 1;
    }
    cmd__info("service", "timezone.conf reloaded (UTC offset=%d)", res.tz_offset_);
    return 0;
}
static int show_svc_list(void)
{
    struct svc_info *svcs = (struct svc_info *)calloc(SVC_MAX_LIST, sizeof(*svcs));
    if (!svcs)
    {
        cmd__err("service", "out of memory");
        return 1;
    }
    int count = parse_status_file(svcs, SVC_MAX_LIST);
    if (count < 0)
    {
        free(svcs);
        cmd__err_errno("service", -count, "cannot read %s", ASI_STATUS_FILE);
        return 1;
    }
    if (count == 0)
    {
        free(svcs);
        cmd__info("service", "no active services reported by init");
        return 0;
    }
    int term_width = fetch_term_width();
    printf("%-12s %-10s %-7s %-13s %s\n", "NAME", "STATUS", "PID", "TYPE", "DESCRIPTION");
    int fixed_width = 12 + 1 + 10 + 1 + 7 + 1 + 13 + 1;
    int max_desc = term_width - fixed_width;
    if (max_desc < 12)
        max_desc = 12;
    if (max_desc >= 128)
        max_desc = 127;
    for (int i = 0; i < count; i++)
    {
        char pid_str[16];
        if (svcs[i].pid_ > 0)
            snprintf(pid_str, sizeof(pid_str), "%d", svcs[i].pid_);
        else
            strcpy(pid_str, "-");
        char desc_buf[128];
        if ((int)strlen(svcs[i].desc_) > max_desc)
        {
            if (max_desc > 3)
            {
                strncpy(desc_buf, svcs[i].desc_, (usize)(max_desc - 3));
                desc_buf[max_desc - 3] = '\0';
                strcat(desc_buf, "...");
            }
            else
            {
                strncpy(desc_buf, svcs[i].desc_, (usize)max_desc);
                desc_buf[max_desc] = '\0';
            }
        }
        else
            snprintf(desc_buf, sizeof(desc_buf), "%s", svcs[i].desc_);
        printf("%-12s %-10s %-7s %-13s %s\n", svcs[i].name_, svcs[i].status_, pid_str, svcs[i].type_, desc_buf);
    }
    free(svcs);
    printf("\n");
    return 0;
}
static int show_svc_status(const char *service_name)
{
    struct svc_info *svcs = (struct svc_info *)calloc(SVC_MAX_LIST, sizeof(*svcs));
    if (!svcs)
    {
        cmd__err("service", "out of memory");
        return 1;
    }
    int count = parse_status_file(svcs, SVC_MAX_LIST);
    if (count < 0)
    {
        free(svcs);
        cmd__err_errno("service", -count, "cannot read %s", ASI_STATUS_FILE);
        return 1;
    }
    for (int i = 0; i < count; i++)
    {
        if (strcmp(svcs[i].name_, service_name) == 0)
        {
            printf("* %s.service - %s\n", svcs[i].name_, svcs[i].desc_);
            printf("     loaded: /System/Configuration/asi.ini (%s)\n", svcs[i].is_enabled_ ? "enabled" : "disabled");
            if (svcs[i].pid_ > 0)
                printf("     active: %s (PID %d)\n", svcs[i].status_, svcs[i].pid_);
            else
                printf("     active: %s\n", svcs[i].status_);
            printf("       type: %s\n", svcs[i].type_);
            if (svcs[i].user_[0])
                printf("       user: %s\n", svcs[i].user_);
            printf("    command: %s\n", svcs[i].cmd_);
            printf("    restart: %s\n\n", svcs[i].restart_ ? "yes" : "no");
            free(svcs);
            return 0;
        }
    }
    free(svcs);
    cmd__err("service", "service '%s' was not found", service_name);
    return 1;
}
static bool is_svc_action(const char *s)
{
    return strcmp(s, "start") == 0 || strcmp(s, "stop") == 0 || strcmp(s, "restart") == 0 || strcmp(s, "status") == 0 || strcmp(s, "enable") == 0 || strcmp(s, "disable") == 0;
}
int main(int argc, char **argv)
{
    if (argc < 2)
        return show_svc_list();
    if (is_help_flag(argv[1]) || strcmp(argv[1], "help") == 0)
    {
        print_usage();
        return 0;
    }
    if (strcmp(argv[1], "list") == 0 || (argc == 2 && strcmp(argv[1], "status") == 0))
        return show_svc_list();
    if (strcmp(argv[1], "posix") == 0)
        return handle_posix_subcmd(argc >= 3 ? argv[2] : "status");
    if (argc >= 3 && strcmp(argv[2], "posix") == 0 && (strcmp(argv[1], "reload") == 0 || strcmp(argv[1], "restart") == 0 || strcmp(argv[1], "check") == 0 || strcmp(argv[1], "status") == 0))
        return handle_posix_subcmd(argv[1]);
    if (strcmp(argv[1], "tz") == 0 && argc >= 3 && strcmp(argv[2], "reload") == 0)
        return handle_tz_reload();
    if (strcmp(argv[1], "check") == 0)
    {
        char reply[256];
        if (send_asi_cmd("CHECK", reply, sizeof(reply)) != 0)
            return 1;
        if (strncmp(reply, "ERR ", 4) == 0)
        {
            cmd__err("service", "%s", reply + 4);
            return 1;
        }
        cmd__info("service", "asi.ini syntax OK");
        return 0;
    }
    if (strcmp(argv[1], "shutdown") == 0)
    {
        char reply[256];
        if (send_asi_cmd("SHUTDOWN", reply, sizeof(reply)) != 0)
            return 1;
        if (strncmp(reply, "ERR ", 4) == 0)
        {
            cmd__err("service", "%s", reply + 4);
            return 1;
        }
        cmd__info("service", "services shutting down");
        return 0;
    }
    if (strcmp(argv[1], "reload") == 0)
    {
        char reply[256];
        if (send_asi_cmd("RELOAD", reply, sizeof(reply)) != 0)
            return 1;
        if (strncmp(reply, "ERR ", 4) == 0)
        {
            cmd__err_line("service", "%s", reply + 4);
            cmd__info("service", "active services kept unchanged");
            return 1;
        }
        cmd__info("service", "configuration reloaded");
        return 0;
    }
    // support both `<service> <action>` and `<action> <service>`
    const char *action = NULL;
    const char *service_name = NULL;
    if (is_svc_action(argv[1]))
    {
        action = argv[1];
        service_name = (argc >= 3) ? argv[2] : NULL;
    }
    else if (argc >= 3 && is_svc_action(argv[2]))
    {
        action = argv[2];
        service_name = argv[1];
    }
    else
    {
        service_name = argv[1];
        action = (argc >= 3) ? argv[2] : "status";
    }
    if (!service_name)
    {
        if (strcmp(action, "status") == 0)
            return show_svc_list();
        cmd__usage_err("service", "missing service name");
        return 1;
    }
    if (strcmp(action, "status") == 0)
        return show_svc_status(service_name);
    static const struct
    {
        const char *act_;
        const char *verb_;
    } verbs[] = {
        {"start", "START"},
        {"stop", "STOP"},
        {"restart", "RESTART"},
        {"enable", "ENABLE"},
        {"disable", "DISABLE"}};
    for (usize i = 0; i < sizeof(verbs) / sizeof(verbs[0]); i++)
    {
        if (strcmp(action, verbs[i].act_) == 0)
        {
            char cmd[64];
            char reply[256];
            snprintf(cmd, sizeof(cmd), "%s %s", verbs[i].verb_, service_name);
            if (send_asi_cmd(cmd, reply, sizeof(reply)) != 0)
                return 1;
            if (strncmp(reply, "ERR ", 4) == 0)
            {
                cmd__err("service", "%s", reply + 4);
                return 1;
            }
            return 0;
        }
    }
    cmd__err("service", "unknown action '%s'", action);
    return 1;
}

// end