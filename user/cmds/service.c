// service.c
// last updated: 17/11/2026
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <triesta_types.h>
#include <unistd.h>
#define ASI_STATUS_FILE "/System/Configuration/services.status"
#define ASI_CMD_FILE    "/System/Configuration/asi.cmd"
struct svc_info
{
    char name_[32];
    char status_[16];
    int pid_;
    int restart_;
    bool is_enabled_;
    char type_[16];
    char desc_[64];
    char cmd_[256];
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
static const char *fetch_status_color(const char *status)
{
    if (strcmp(status, "stopped") == 0)
        return "\033[33m";
    if (strcmp(status, "disabled") == 0)
        return "\033[90m";
    if (strcmp(status, "failed") == 0)
        return "\033[31m";
    return "\033[32m";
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
        else if (strncmp(token, "DESC=", 5) == 0)
            strncpy(out_svc->desc_, token + 5, 63);
        else if (strncmp(token, "CMD=", 4) == 0)
            strncpy(out_svc->cmd_, token + 4, 255);
    }
}
static int parse_status_file(struct svc_info *out_svcs, int max_svcs)
{
    errno = 0;
    int fd = open(ASI_STATUS_FILE, O_RDONLY);
    if (fd < 0)
        return -(errno ? errno : err_acces);
    char line[512];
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
        else if (pos < 511)
            line[pos++] = ch;
    }
    close(fd);
    return count;
}
static void print_usage(void)
{
    printf("Usage: service <command> [args]\n");
    printf("       service [service_name] <action>\n\n");
    printf("Commands:\n");
    printf("  list, status                 List all system services\n");
    printf("  reload                       Reload /System/Configuration/asi.ini\n");
    printf("  help                         Show this help message\n\n");
    printf("Actions:\n");
    printf("  <service> status             Show detailed status of service\n");
    printf("  <service> start              Start service\n");
    printf("  <service> stop               Stop service\n");
    printf("  <service> restart            Restart service\n\n");
}
static int send_asi_cmd(const char *cmd)
{
    if (getuid() != 0)
    {
        printf("service: operation requires root privileges\n");
        return -err_perm;
    }
    int fd = open(ASI_CMD_FILE, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    if (fd < 0)
    {
        printf("service: failed to write control queue (%s)\n\n", ASI_CMD_FILE);
        return -err_io;
    }
    write(fd, cmd, strlen(cmd));
    write(fd, "\n", 1);
    close(fd);
    // wake PID 1 (asi) to consume command file
    kill(1, SIGHUP);
    // wait up to 500 ms for acknowledgement
    for (int i = 0; i < 10; i++)
    {
        sleep(50);
        int test_fd = open(ASI_CMD_FILE, 0);
        if (test_fd < 0)
            return 0;
        close(test_fd);
    }
    return 0;
}
static int show_svc_list(void)
{
    struct svc_info svcs[16];
    int count = parse_status_file(svcs, 16);
    if (count < 0)
    {
        printf("service: cannot read %s: %s\n\n", ASI_STATUS_FILE, strerror(-count));
        return 1;
    }
    if (count == 0)
    {
        printf("No active services reported by init.\n\n");
        return 0;
    }
    int term_width = fetch_term_width();
    printf("%-12s %-10s %-7s %-13s %s\n", "NAME", "STATUS", "PID", "TYPE", "DESCRIPTION");
    int fixed_width = 12 + 1 + 10 + 1 + 7 + 1 + 13 + 1;
    int max_desc = term_width - fixed_width;
    if (max_desc < 12)
        max_desc = 12;
    for (int i = 0; i < count; i++)
    {
        char pid_str[16];
        if (svcs[i].pid_ > 0)
            snprintf(pid_str, sizeof(pid_str), "%d", svcs[i].pid_);
        else
            strcpy(pid_str, "-");
        const char *color = fetch_status_color(svcs[i].status_);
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
            strcpy(desc_buf, svcs[i].desc_);
        printf("%-12s %s%-10s\033[0m %-7s %-13s %s\n", svcs[i].name_, color, svcs[i].status_, pid_str, svcs[i].type_, desc_buf);
    }
    return 0;
}
static int show_svc_status(const char *service_name)
{
    struct svc_info svcs[16];
    int count = parse_status_file(svcs, 16);
    if (count < 0)
    {
        printf("service: cannot read %s: %s\n\n", ASI_STATUS_FILE, strerror(-count));
        return 1;
    }
    for (int i = 0; i < count; i++)
    {
        if (strcmp(svcs[i].name_, service_name) == 0)
        {
            const char *color = fetch_status_color(svcs[i].status_);
            printf("%s* %s.service\033[0m - %s\n", color, svcs[i].name_, svcs[i].desc_);
            printf("     Loaded: /System/Configuration/asi.ini (%s)\n", svcs[i].is_enabled_ ? "enabled" : "disabled");
            if (svcs[i].pid_ > 0)
                printf("     Active: %s%s\033[0m (PID %d)\n", color, svcs[i].status_, svcs[i].pid_);
            else
                printf("     Active: %s%s\033[0m\n", color, svcs[i].status_);
            printf("       Type: %s\n", svcs[i].type_);
            printf("    Command: %s\n", svcs[i].cmd_);
            printf("    Restart: %s\n\n", svcs[i].restart_ ? "yes" : "no");
            return 0;
        }
    }
    printf("service: service '%s' not found\n\n", service_name);
    return 1;
}
static bool is_svc_action(const char *s)
{
    return strcmp(s, "start") == 0 || strcmp(s, "stop") == 0 || strcmp(s, "restart") == 0 || strcmp(s, "status") == 0;
}
int main(int argc, char **argv)
{
    if (argc < 2)
        return show_svc_list();
    if (strcmp(argv[1], "-h") == 0 || strcmp(argv[1], "--help") == 0 || strcmp(argv[1], "help") == 0 || strcmp(argv[1], "/?") == 0)
    {
        print_usage();
        return 0;
    }
    if (strcmp(argv[1], "list") == 0 || (argc == 2 && strcmp(argv[1], "status") == 0))
        return show_svc_list();
    if (strcmp(argv[1], "reload") == 0)
    {
        if (send_asi_cmd("RELOAD") == 0)
        {
            printf("Configuration reloaded.\n\n");
            return 0;
        }
        return 1;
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
        printf("service: missing service name for '%s'\n\n", action);
        print_usage();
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
        {"restart", "RESTART"}
    };
    for (usize i = 0; i < sizeof(verbs) / sizeof(verbs[0]); i++)
    {
        if (strcmp(action, verbs[i].act_) == 0)
        {
            char cmd[64];
            snprintf(cmd, sizeof(cmd), "%s %s", verbs[i].verb_, service_name);
            return (send_asi_cmd(cmd) == 0) ? 0 : 1;
        }
    }
    printf("service: unknown action '%s'\n\n", action);
    print_usage();
    return 1;
}

// end