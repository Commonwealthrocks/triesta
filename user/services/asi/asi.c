// asi.c
// last updated: 17/11/2026
#include <fcntl.h>
#include <ini.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <triesta_types.h>
#include <unistd.h>
#define MAX_SERVICES    16
#define ASI_CONFIG_FILE "/System/Configuration/asi.ini"
#define ASI_STATUS_FILE "/System/Configuration/services.status"
#define ASI_CMD_FILE    "/System/Configuration/asi.cmd"
struct service
{
    char name_[32];
    char desc_[64];
    char cmd_[256];
    char type_[16];
    char user_[32];
    bool is_enabled_;
    bool should_restart_;
    int pid_;
    int restart_cnt_;
    char status_[16];
};
static struct service services__[MAX_SERVICES];
static int num_services__ = 0;
static bool is_quiet_boot__ = true;
static volatile bool is_reload_pend__ = false;
static void asi__handle_sighup(int sig)
{
    if (sig == SIGHUP)
        is_reload_pend__ = true;
}
static bool has_file(const char *path)
{
    int fd = open(path, 0);
    if (fd >= 0)
    {
        close(fd);
        return true;
    }
    return false;
}
static int asi__spawn_cmd(const char *cmd_line)
{
    if (!cmd_line || !cmd_line[0])
        return -err_inval;
    char binary[128];
    int i = 0;
    while (cmd_line[i] && cmd_line[i] != ' ' && cmd_line[i] != '\t' && i < 127)
    {
        binary[i] = cmd_line[i];
        i++;
    }
    binary[i] = '\0';
    return spawn(binary, cmd_line);
}
static struct service *grp_service(const char *name)
{
    for (int i = 0; i < num_services__; i++)
    {
        if (strcmp(services__[i].name_, name) == 0)
            return &services__[i];
    }
    return NULL;
}
static struct service *asi__get_or_add_service(const char *name)
{
    struct service *s = grp_service(name);
    if (s)
        return s;
    if (num_services__ >= MAX_SERVICES)
        return NULL;
    s = &services__[num_services__++];
    memset(s, 0, sizeof(struct service));
    strncpy(s->name_, name, 31);
    s->pid_ = -1;
    strcpy(s->status_, "stopped");
    return s;
}
static void asi__write_status(void)
{
    int fd = open(ASI_STATUS_FILE, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0)
        return;
    char buf[512];
    for (int i = 0; i < num_services__; i++)
    {
        struct service *s = &services__[i];
        int len = snprintf( buf, sizeof(buf), "NAME=%s|STATUS=%s|PID=%d|RESTART=%d|ENABLED=%d|" "TYPE=%s|DESC=%s|CMD=%s\n", s->name_, s->status_, s->pid_, s->should_restart_ ? 1 : 0, s->is_enabled_ ? 1 : 0, s->type_, s->desc_, s->cmd_);
        if (len > 0)
            write(fd, buf, (u32)len);
    }
    close(fd);
    chmod(ASI_STATUS_FILE, 0644);
}
static void asi__try_register_header(char *line)
{
    char *p = line;
    while (*p == ' ' || *p == '\t')
        p++;
    if (*p == '[' && (strncmp(p, "[service:", 9) == 0 || strncmp(p, "[SERVICE:", 9) == 0))
    {
        char *name_start = p + 9;
        char *end = strchr(name_start, ']');
        if (end)
        {
            *end = '\0';
            asi__get_or_add_service(name_start);
        }
    }
}
static void asi__discover_services(void)
{
    int fd = open(ASI_CONFIG_FILE, 0);
    if (fd < 0)
        return;
    char line[256];
    int pos = 0;
    char ch;
    while (read(fd, &ch, 1) == 1)
    {
        if (ch == '\r')
            continue;
        if (ch == '\n')
        {
            line[pos] = '\0';
            pos = 0;
            asi__try_register_header(line);
        }
        else if (pos < 255)
            line[pos++] = ch;
    }
    if (pos > 0)
    {
        line[pos] = '\0';
        asi__try_register_header(line);
    }
    close(fd);
}
static void asi__load_config(bool is_initial)
{
    if (!has_file(ASI_CONFIG_FILE))
        return;
    is_quiet_boot__ = ini_get_int(ASI_CONFIG_FILE, "system", "quiet_boot", 1, 0, 1) != 0;
    asi__get_or_add_service("startup");
    asi__get_or_add_service("console");
    asi__get_or_add_service("telnetd");
    asi__discover_services();
    for (int i = 0; i < num_services__; i++)
    {
        struct service *s = &services__[i];
        char sec[64];
        snprintf(sec, sizeof(sec), "service:%s", s->name_);
        ini_get_string(ASI_CONFIG_FILE, sec, "description", s->desc_, sizeof(s->desc_), s->name_);
        ini_get_string(ASI_CONFIG_FILE, sec, "command", s->cmd_, sizeof(s->cmd_), "");
        ini_get_string(ASI_CONFIG_FILE, sec, "type", s->type_, sizeof(s->type_), "daemon");
        ini_get_string(ASI_CONFIG_FILE, sec, "user", s->user_, sizeof(s->user_), "root");
        s->should_restart_ = ini_get_int(ASI_CONFIG_FILE, sec, "restart", 1, 0, 1) != 0;
        s->is_enabled_ = ini_get_int(ASI_CONFIG_FILE, sec, "enabled", 1, 0, 1) != 0;
        if (s->is_enabled_ && s->user_[0] != '\0' && strcmp(s->user_, "root") != 0 && ini_get_bool("/System/Configuration/users.ini", s->user_, "nologin", 0))
        {
            printf("[ ASI ] Service '%s' blocked: user '%s' has nologin\n", s->name_, s->user_);
            s->is_enabled_ = false;
        }
        if (s->cmd_[0] == '\0')
        {
            if (strcmp(s->name_, "startup") == 0)
            {
                strcpy(s->cmd_, "/System/shell.elf /System/Configuration/startup.sh");
                strcpy(s->type_, "oneshot");
            }
            else if (strcmp(s->name_, "console") == 0)
            {
                strcpy(s->cmd_, "/System/shell.elf -u Common");
                strcpy(s->type_, "interactive");
            }
            else if (strcmp(s->name_, "telnetd") == 0)
            {
                strcpy(s->cmd_, "/System/Server/telnetd.elf");
                strcpy(s->type_, "daemon");
            }
        }
    }
    if (is_initial)
    {
        // start oneshot, then daemons, then interactive console
        const char *phases[3] = {"oneshot", "daemon", "interactive"};
        for (int p = 0; p < 3; p++)
        {
            for (int i = 0; i < num_services__; i++)
            {
                struct service *s = &services__[i];
                if (strcmp(s->type_, phases[p]) != 0)
                    continue;
                if (!s->is_enabled_)
                {
                    s->pid_ = -1;
                    strcpy(s->status_, "disabled");
                }
                else if (p == 0)
                {
                    if (has_file("/System/Configuration/startup.sh") || has_file("/System/Configuration/startup.bat"))
                    {
                        int spid = asi__spawn_cmd(s->cmd_);
                        if (spid > 0)
                        {
                            int st = 0;
                            waitpid(spid, &st, 0);
                        }
                    }
                    s->pid_ = -1;
                    strcpy(s->status_, "stopped");
                }
                else
                {
                    s->pid_ = asi__spawn_cmd(s->cmd_);
                    strcpy(s->status_, s->pid_ > 0 ? "running" : "failed");
                    if (p == 1 && !is_quiet_boot__ && s->pid_ > 0)
                        printf("[ ASI ] Spawned daemon '%s' [PID %d]\n", s->name_, s->pid_);
                }
                asi__write_status();
            }
        }
    }
    else
    {
        for (int i = 0; i < num_services__; i++)
        {
            struct service *s = &services__[i];
            if (s->is_enabled_)
            {
                if (s->pid_ <= 0 && strcmp(s->type_, "oneshot") != 0)
                {
                    s->pid_ = asi__spawn_cmd(s->cmd_);
                    strcpy(s->status_, s->pid_ > 0 ? "running" : "failed");
                    printf("[ ASI ] Started service '%s' [PID %d]\n", s->name_, s->pid_);
                }
            }
            else if (s->pid_ > 0)
            {
                printf("[ ASI ] Stopping service '%s' [PID %d]\n", s->name_, s->pid_);
                kill(s->pid_, 15);
                s->pid_ = -1;
                strcpy(s->status_, "disabled");
            }
        }
    }
    asi__write_status();
}
static void asi__handle_ctrl_file(void)
{
    int fd = open(ASI_CMD_FILE, 0);
    if (fd < 0)
        return;
    char cmd[256];
    int pos = 0;
    char ch;
    while (read(fd, &ch, 1) == 1 && pos < 255)
    {
        if (ch == '\r' || ch == '\n')
            break;
        cmd[pos++] = ch;
    }
    cmd[pos] = '\0';
    close(fd);
    unlink(ASI_CMD_FILE);
    char *p = cmd;
    while (*p == ' ' || *p == '\t')
        p++;
    if (*p == '\0')
        return;
    if (strcmp(p, "RELOAD") == 0)
    {
        printf("[ ASI ] Control command: RELOAD\n");
        asi__load_config(false);
        return;
    }
    if (strncmp(p, "START ", 6) == 0)
    {
        char *target = p + 6;
        while (*target == ' ' || *target == '\t')
            target++;
        struct service *s = grp_service(target);
        if (s)
        {
            s->is_enabled_ = true;
            char sec[64];
            snprintf(sec, sizeof(sec), "service:%s", s->name_);
            ini_set_string(ASI_CONFIG_FILE, sec, "enabled", "1");
            if (s->pid_ <= 0)
            {
                s->pid_ = asi__spawn_cmd(s->cmd_);
                strcpy(s->status_, s->pid_ > 0 ? "running" : "failed");
                printf("[ ASI ] Started service '%s' [PID %d]\n", s->name_, s->pid_);
            }
            asi__write_status();
        }
        return;
    }
    if (strncmp(p, "STOP ", 5) == 0)
    {
        char *target = p + 5;
        while (*target == ' ' || *target == '\t')
            target++;
        struct service *s = grp_service(target);
        if (s)
        {
            s->is_enabled_ = false;
            char sec[64];
            snprintf(sec, sizeof(sec), "service:%s", s->name_);
            ini_set_string(ASI_CONFIG_FILE, sec, "enabled", "0");
            if (s->pid_ > 0)
            {
                printf("[ ASI ] Stopping service '%s' [PID %d]\n", s->name_, s->pid_);
                kill(s->pid_, 15);
                s->pid_ = -1;
            }
            strcpy(s->status_, "stopped");
            asi__write_status();
        }
        return;
    }
    if (strncmp(p, "RESTART ", 8) == 0)
    {
        char *target = p + 8;
        while (*target == ' ' || *target == '\t')
            target++;
        struct service *s = grp_service(target);
        if (s)
        {
            s->is_enabled_ = true;
            if (s->pid_ > 0)
            {
                printf("[ ASI ] Terminating old instance '%s' [PID %d]\n", s->name_, s->pid_);
                kill(s->pid_, 15);
                s->pid_ = -1;
            }
            sleep(100);
            s->pid_ = asi__spawn_cmd(s->cmd_);
            strcpy(s->status_, s->pid_ > 0 ? "running" : "failed");
            printf("[ ASI ] Restarted service '%s' [PID %d]\n", s->name_, s->pid_);
            asi__write_status();
        }
    }
}
int main(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    setuser(0, "root");
    chdir("/");
    signal(SIGHUP, asi__handle_sighup);
    asi__load_config(true);
    if (!is_quiet_boot__)
        printf("ASI (A System Initializer) [PID %d] active.\n", getpid());
    for (;;)
    {
        if (is_reload_pend__)
        {
            is_reload_pend__ = false;
            printf("[ ASI ] Received SIGHUP -> Reloading config...\n");
            asi__load_config(false);
        }
        if (has_file(ASI_CMD_FILE))
            asi__handle_ctrl_file();
        int status = 0;
        int reaped = waitpid(-1, &status, WNOHANG);
        while (reaped > 0)
        {
            struct service *matched = NULL;
            for (int i = 0; i < num_services__; i++)
            {
                if (services__[i].pid_ == reaped)
                {
                    matched = &services__[i];
                    break;
                }
            }
            if (matched)
            {
                matched->pid_ = -1;
                if (matched->is_enabled_ && matched->should_restart_)
                {
                    matched->restart_cnt_++;
                    sleep(200);
                    matched->pid_ = asi__spawn_cmd(matched->cmd_);
                    strcpy(matched->status_, matched->pid_ > 0 ? "running" : "failed");
                    if (!is_quiet_boot__)
                        printf("[ ASI ] Respawned service '%s' [PID %d]\n", matched->name_, matched->pid_);
                }
                else
                    strcpy(matched->status_, "stopped");
                asi__write_status();
            }
            reaped = waitpid(-1, &status, WNOHANG);
        }
        // failsafe to keep interactive console alive
        struct service *con = grp_service("console");
        if (con && con->is_enabled_ && con->pid_ <= 0)
        {
            sleep(500);
            con->pid_ = asi__spawn_cmd(con->cmd_);
            if (con->pid_ <= 0)
            {
                printf("[ ASI FATAL ] Console failed, fallback root shell\n");
                con->pid_ = spawn("/System/shell.elf", "shell");
            }
            strcpy(con->status_, con->pid_ > 0 ? "running" : "failed");
            asi__write_status();
        }
        sleep(50);
    }
    return 0;
}

// end