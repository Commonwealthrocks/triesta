// execute.c
// last updated: 26/11/2026
#include "shell.h"
#include <errno.h>
#include <poll.h>
#include <sys/stat.h>
#include <sys/wait.h>
int shell__exec_script(const char *path)
{
    int fd = open(path, 0);
    if (fd < 0)
    {
        int saved_err = errno;
        fprintf(stderr, "shell: '%s': %s\n\n", path, shell__win_err_msg(saved_err, false));
        return -err_noent;
    }
    char line[2048];
    int line_pos = 0;
    char ch;
    int ret = 0;
    while (read(fd, (u8 *)&ch, 1) == 1)
    {
        if (ch == '\r')
            continue;
        if (ch == '\n')
        {
            line[line_pos] = '\0';
            line_pos = 0;
            char *p = line;
            while (*p == ' ' || *p == '\t')
                p++;
            if (*p == '\0' || *p == '#' || strncmp(p, "REM ", 4) == 0 ||
                strncmp(p, "rem ", 4) == 0)
                continue;
            ret = shell__exec_cmd(p);
            shell_last_exit__ = ret;
        }
        else if (line_pos < (int)sizeof(line) - 1)
        {
            line[line_pos++] = ch;
        }
    }
    if (line_pos > 0)
    {
        line[line_pos] = '\0';
        char *p = line;
        while (*p == ' ' || *p == '\t')
            p++;
        if (*p != '\0' && *p != '#' && strncmp(p, "REM ", 4) != 0 &&
            strncmp(p, "rem ", 4) != 0)
        {
            ret = shell__exec_cmd(p);
            shell_last_exit__ = ret;
        }
    }
    close(fd);
    return ret;
}
static int exec__split_argv(const char *input, char *out_storage, usize storage_sz, char **out_argv, int max_args)
{
    int argc = 0;
    usize spos = 0;
    const char *p = input ? input : "";
    while (*p && argc < max_args - 1)
    {
        while (*p == ' ' || *p == '\t')
            p++;
        if (!*p)
            break;
        out_argv[argc++] = out_storage + spos;
        char q = 0;
        while (*p)
        {
            if (q == 0)
            {
                if (*p == ' ' || *p == '\t')
                    break;
                if (*p == '"' || *p == '\'')
                {
                    q = *p++;
                    continue;
                }
                if (*p == '\\' && is_shell_escape_char(p[1]))
                {
                    p++;
                    if (spos + 1 < storage_sz)
                        out_storage[spos++] = *p;
                    p++;
                    continue;
                }
            }
            else if (*p == q)
            {
                q = 0;
                p++;
                continue;
            }
            if (spos + 1 < storage_sz)
                out_storage[spos++] = *p;
            p++;
        }
        if (spos < storage_sz)
            out_storage[spos++] = '\0';
        else
            out_storage[storage_sz - 1] = '\0';
    }
    out_argv[argc] = NULL;
    return argc;
}
static int exec__run_binary(const char *path, const char *input, bool is_bg)
{
    struct stat st;
    if (stat(path, &st) < 0 || st.is_dir || S_ISDIR(st.st_mode))
        return -err_noent;
    char arg_buf[2048];
    char *argv[128];
    int argc = exec__split_argv(input, arg_buf, sizeof(arg_buf), argv, 128);
    if (argc == 0)
    {
        argv[0] = (char *)path;
        argv[1] = NULL;
    }
    if (!is_bg && isatty(0) && isatty(1))
    {
        struct pollfd pre = {0, POLLIN, 0};
        if (poll(&pre, 1, 0) == 0)
            shell__probe_winsize();
    }
    int pid = fork();
    if (pid < 0)
        return -err_again;
    if (pid == 0)
    {
        setpgid(0, 0);
        signal(SIGINT, SIG_DFL);
        signal(SIGTSTP, SIG_DFL);
        signal(SIGTTIN, SIG_DFL);
        signal(SIGTTOU, SIG_DFL);
        if (!is_bg && isatty(0))
            tcsetpgrp(0, getpid());
        execve(path, argv, environ);
        int saved_err = errno;
        fprintf(stderr, "shell: '%s': %s\n\n", path, shell__win_err_msg(saved_err, false));
        _exit((saved_err == EACCES || saved_err == ENOEXEC) ? 126 : 127);
    }
    setpgid(pid, pid);
    if (is_bg)
    {
        jobs__add(pid, input);
        return 0;
    }
    int shell_pgrp = getpgrp();
    if (isatty(0))
        tcsetpgrp(0, pid);
    int status = 0;
    int wr = waitpid(pid, &status, WUNTRACED);
    if (isatty(0) && shell_pgrp > 0)
        tcsetpgrp(0, shell_pgrp);
    if (wr < 0)
        return -err_io;
    if (WIFEXITED(status))
        return WEXITSTATUS(status);
    if (WIFSIGNALED(status))
        return 128 + WTERMSIG(status);
    if (WIFSTOPPED(status))
        return 128 + WSTOPSIG(status);
    return status;
}
static void exec__expand_aliases(char *buf, usize cap)
{
    char visited[8][64];
    int nvis = 0;
    for (int depth = 0; depth < 8; depth++)
    {
        int i = 0;
        while (buf[i] == ' ' || buf[i] == '\t')
            i++;
        if (buf[i] == '\0' || buf[i] == '"' || buf[i] == '\'' || buf[i] == '\\')
            return;
        int start = i;
        while (buf[i] && buf[i] != ' ' && buf[i] != '\t' && i - start < 63)
        {
            if (buf[i] == '/' || buf[i] == '\\' || buf[i] == '=')
                return;
            i++;
        }
        int wlen = i - start;
        if (wlen <= 0 || wlen >= 63)
            return;
        char word[64];
        memcpy(word, buf + start, (usize)wlen);
        word[wlen] = '\0';
        bool seen = false;
        for (int v = 0; v < nvis; v++)
        {
            if (strcmp(visited[v], word) == 0)
            {
                seen = true;
                break;
            }
        }
        if (seen)
            return;
        const char *rep = alias__lookup(word);
        if (!rep)
            return;
        snprintf(visited[nvis++], sizeof(visited[0]), "%s", word);
        char next_buf[2048];
        snprintf(next_buf, sizeof(next_buf), "%s%s", rep, buf + i);
        snprintf(buf, cap, "%s", next_buf);
    }
}
static void exec__print_unrecognized(const char *cmd)
{
    fprintf(stderr, "'%s' is not recognized as an internal or external command,\n", cmd);
    fprintf(stderr, "operable program or batch file.\n\n");
}
int shell__exec_one(char *input)
{
    return shell__exec_one_ex(input, false);
}
int shell__exec_one_ex(char *input, bool is_bg)
{
    if (input[0] == '\0')
        return 0;
    char aliased[2048];
    snprintf(aliased, sizeof(aliased), "%s", input);
    exec__expand_aliases(aliased, sizeof(aliased));
    input = aliased;
    char cmd_expanded[2048];
    shell__expand_cmdsub(input, cmd_expanded, (int)sizeof(cmd_expanded));
    input = cmd_expanded;
    if (input[0] == '\0')
        return 0;
    char var_expanded[2048];
    shell__expand_vars(input, var_expanded, (int)sizeof(var_expanded));
    input = var_expanded;
    if (input[0] == '\0')
        return 0;
    char expanded[2048];
    shell__expand_globs(input, expanded, (int)sizeof(expanded));
    input = expanded;
    while (*input == ' ' || *input == '\t')
        input++;
    if (input[0] == '\0')
        return 0;
    if (input[0] == '\\' && input[1] != '\0' && input[1] != '\\')
    {
        bool other_sep = false;
        for (int k = 1; input[k] && input[k] != ' ' && input[k] != '\t'; k++)
        {
            if (input[k] == '/' || input[k] == '\\')
            {
                other_sep = true;
                break;
            }
        }
        if (!other_sep)
            input++;
    }
    int builtin_exit = 0;
    if (shell__try_builtin(input, &builtin_exit))
        return builtin_exit;
    char cmd[256];
    int i = 0;
    if (input[0] == '"' || input[0] == '\'')
    {
        char q = input[0];
        int j = 1;
        while (input[j] && input[j] != q && i < 255)
            cmd[i++] = input[j++];
    }
    else
    {
        while (input[i] && input[i] != ' ' && input[i] != '\t' && i < 255)
        {
            cmd[i] = input[i];
            i++;
        }
    }
    cmd[i] = '\0';
    bool has_sep = false;
    for (int k = 0; cmd[k]; k++)
    {
        if (cmd[k] == '/' || cmd[k] == '\\')
        {
            has_sep = true;
            break;
        }
    }
    int clen = (int)strlen(cmd);
    if (has_sep && ((clen > 3 && strcmp(cmd + clen - 3, ".sh") == 0) ||
                    (clen > 4 && strcmp(cmd + clen - 4, ".bat") == 0)))
    {
        int fd_s = open(cmd, 0);
        if (fd_s >= 0)
        {
            close(fd_s);
            if (is_bg)
            {
                char sh_cmd[256];
                snprintf(sh_cmd, sizeof(sh_cmd), "shell %s", input);
                int pid = spawn("/System/shell.elf", sh_cmd);
                if (pid > 0)
                {
                    jobs__add(pid, input);
                    return 0;
                }
            }
            return shell__exec_script(cmd);
        }
    }
    const char *actual_cmd = cmd;
    if (strcmp(cmd, "desktop") == 0 || strcmp(cmd, "gui") == 0 ||
        strcmp(cmd, "win") == 0)
    {
        printf("TriestaOS is operating as a pure headless OS\n");
        printf("graphical desktop components have been retired\n");
        printf("Type 'help' to list available CLI tools\n\n");
        return 0;
    }
    if (has_sep)
    {
        int err = exec__run_binary(cmd, input, is_bg);
        if (err < 0)
        {
            char try_elf[256];
            snprintf(try_elf, sizeof(try_elf), "%s.elf", cmd);
            err = exec__run_binary(try_elf, input, is_bg);
        }
        if (err < 0)
            exec__print_unrecognized(cmd);
        return err;
    }
    const char *path_env = getenv("PATH");
    if (!path_env || path_env[0] == '\0')
        path_env = "/usr/bin;/bin;\\System\\Commands;C:\\System\\Commands";
    char path_buf[512];
    strncpy(path_buf, path_env, sizeof(path_buf) - 1);
    path_buf[sizeof(path_buf) - 1] = '\0';
    char *dir = path_buf;
    while (*dir)
    {
        while (*dir == ' ' || *dir == ';' || *dir == ':')
            dir++;
        if (*dir == '\0')
            break;
        char *next = dir;
        while (*next && *next != ';' && *next != ':')
            next++;
        char save = *next;
        *next = '\0';
        usize dlen = strlen(dir);
        while (dlen > 1 && (dir[dlen - 1] == '/' || dir[dlen - 1] == '\\'))
            dlen--;
        char sep = (strchr(dir, '/') != NULL) ? '/' : '\\';
        char dir_clean[128];
        if (dlen >= sizeof(dir_clean))
            dlen = sizeof(dir_clean) - 1;
        memcpy(dir_clean, dir, dlen);
        dir_clean[dlen] = '\0';
        const char *fmt_sep =
            (dlen == 1 && (dir_clean[0] == '/' || dir_clean[0] == '\\')) ? "" : (sep == '/' ? "/" : "\\");
        char exec_path[256];
        const char *exts[3] = {".elf", "", ".exe"};
        for (int ei = 0; ei < 3; ei++)
        {
            snprintf(exec_path, sizeof(exec_path), "%s%s%s%s", dir_clean, fmt_sep, actual_cmd, exts[ei]);
            int err = exec__run_binary(exec_path, input, is_bg);
            if (err >= 0)
                return err;
        }
        if (save == '\0')
            break;
        dir = next + 1;
    }
    struct stat cwd_st;
    char local_elf[256];
    snprintf(local_elf, sizeof(local_elf), "%s.elf", cmd);
    const char *local_hint = NULL;
    if (stat(cmd, &cwd_st) == 0 && !cwd_st.is_dir && !S_ISDIR(cwd_st.st_mode))
        local_hint = cmd;
    else if (stat(local_elf, &cwd_st) == 0 && !cwd_st.is_dir && !S_ISDIR(cwd_st.st_mode))
        local_hint = local_elf;
    if (local_hint)
    {
        fprintf(stderr, "'%s' was not found in the system path; did you mean './%s'?\n\n", cmd, local_hint);
        return -err_noent;
    }
    exec__print_unrecognized(cmd);
    return -err_noent;
}

// end