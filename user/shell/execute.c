// execute.c
// last updated: 26/12/2026
#include "shell.h"
#include <ctype.h>
#include <errno.h>
#include <poll.h>
#include <sys/stat.h>
#include <sys/wait.h>
bool is_shell_reset_child_sigs__ = false;
int shell__exec_script(const char *path)
{
    int fd = open(path, 0);
    if (fd < 0)
    {
        int saved_err = errno;
        fprintf(stderr, "sh: %s: %s\n", path, strerror(saved_err));
        return 127;
    }
    usize cap = 4096;
    usize len = 0;
    char *buf = (char *)malloc(cap);
    if (!buf)
    {
        close(fd);
        return 1;
    }
    for (;;)
    {
        if (len + 1024 >= cap)
        {
            usize ncap = cap * 2;
            if (ncap > 64 * 1024 * 1024)
            {
                fprintf(stderr, "sh: %s: script too large\n", path);
                free(buf);
                close(fd);
                return 1;
            }
            char *nb = (char *)realloc(buf, ncap);
            if (!nb)
            {
                fprintf(stderr, "sh: %s: out of memory\n", path);
                free(buf);
                close(fd);
                return 1;
            }
            buf = nb;
            cap = ncap;
        }
        int n = read(fd, (u8 *)(buf + len), (u32)(cap - len - 1));
        if (n <= 0)
            break;
        len += (usize)n;
    }
    close(fd);
    buf[len] = '\0';
    int ret = shell__exec_posix_block(buf);
    free(buf);
    return has_shell_exit__ ? shell_exit_code__ : shell__normalize_exit(ret);
}
int shell__split_argv(const char *input, char *out_storage, usize storage_sz, char **out_argv, int max_args)
{
    int argc = 0;
    usize spos = 0;
    const char *p = input ? input : "";
    while (*p && argc < max_args - 1)
    {
        while (*p == ' ' || *p == '\t' || *p == '\n' || *p == SHELL_CTL_DELIM)
            p++;
        if (!*p)
            break;
        out_argv[argc++] = out_storage + spos;
        char q = 0;
        while (*p)
        {
            if (*p == SHELL_CTL_ESC && p[1])
            {
                p++;
                if (spos + 1 < storage_sz)
                    out_storage[spos++] = *p;
                p++;
                continue;
            }
            if (q == 0)
            {
                if (*p == ' ' || *p == '\t' || *p == '\n' || *p == SHELL_CTL_DELIM)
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
            else if (q == '"' && *p == '\\' && (p[1] == '"' || p[1] == '\\' || p[1] == '$' || p[1] == '`'))
            {
                p++;
                if (spos + 1 < storage_sz)
                    out_storage[spos++] = *p;
                p++;
                continue;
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
static bool is_exec_drive_colon(const char *entry_start, const char *colon_pos)
{
    if (!entry_start || !colon_pos || *colon_pos != ':')
        return false;
    usize idx = (usize)(colon_pos - entry_start);
    if (idx == 1)
    {
        char c = entry_start[0];
        bool is_alpha = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
        return is_alpha && colon_pos[1] == '/';
    }
    if (idx >= 3 && entry_start[0] == '_')
    {
        usize k = 1;
        while (k + 1 < idx && entry_start[k] >= '0' && entry_start[k] <= '9')
            k++;
        char c = entry_start[idx - 1];
        bool is_alpha = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
        return k == idx - 1 && is_alpha && colon_pos[1] == '/';
    }
    return false;
}
static int exec__run_binary(const char *path, const char *input, bool is_bg)
{
    struct stat st;
    if (stat(path, &st) < 0 || st.is_dir || S_ISDIR(st.st_mode))
        return -err_noent;
    usize in_len = input ? strlen(input) : 0;
    usize abuf_sz = in_len + 32;
    if (abuf_sz > SHELL_LINE_MAX)
        abuf_sz = SHELL_LINE_MAX;
    int arg_cap = (int)(in_len / 2) + 16;
    if (arg_cap < 64)
        arg_cap = 64;
    if (arg_cap > SHELL_MAX_ARGS)
        arg_cap = SHELL_MAX_ARGS;
    char *arg_buf = (char *)malloc(abuf_sz);
    char **argv = (char **)malloc((usize)arg_cap * sizeof(char *));
    if (!arg_buf || !argv)
    {
        free(arg_buf);
        free(argv);
        return -err_nomem;
    }
    int argc = shell__split_argv(input, arg_buf, abuf_sz, argv, arg_cap);
    if (argc == 0)
    {
        argv[0] = (char *)path;
        argv[1] = NULL;
    }
    bool is_jobctl = is_shell_interactive__;
    fflush(stdout);
    fflush(stderr);
    int pid = fork();
    if (pid < 0)
    {
        free(arg_buf);
        free(argv);
        return -err_again;
    }
    if (pid == 0)
    {
        bool should_reset_sigs = is_jobctl || is_shell_reset_child_sigs__;
        is_shell_interactive__ = false;
        is_shell_reset_child_sigs__ = false;
        if (is_jobctl || is_bg)
            setpgid(0, 0);
        if (is_jobctl && !is_bg && isatty(0))
            tcsetpgrp(0, getpid());
        if (should_reset_sigs)
        {
            signal(SIGINT, SIG_DFL);
            signal(SIGQUIT, SIG_DFL);
            signal(SIGTSTP, SIG_DFL);
            signal(SIGTTIN, SIG_DFL);
            signal(SIGTTOU, SIG_DFL);
        }
        execve(path, argv, environ);
        int saved_err = errno;
        fprintf(stderr, "sh: %s: %s\n", path, strerror(saved_err));
        _exit((saved_err == EACCES || saved_err == ENOEXEC) ? 126 : 127);
    }
    free(arg_buf);
    free(argv);
    if (is_jobctl || is_bg)
        setpgid(pid, pid);
    if (is_bg)
    {
        jobs__add(pid, input);
        return 0;
    }
    int shell_pgrp = is_jobctl ? getpgrp() : 0;
    if (is_jobctl && isatty(0))
        tcsetpgrp(0, pid);
    int status = 0;
    int wr = -1;
    for (;;)
    {
        wr = waitpid(pid, &status, is_jobctl ? WUNTRACED : 0);
        if (wr < 0 && errno == EINTR)
            continue;
        break;
    }
    if (is_jobctl && isatty(0) && shell_pgrp > 0)
        tcsetpgrp(0, shell_pgrp);
    if (wr < 0)
        return -err_io;
    if (WIFEXITED(status))
        return WEXITSTATUS(status);
    if (WIFSIGNALED(status))
        return 128 + WTERMSIG(status);
    if (is_jobctl && WIFSTOPPED(status))
    {
        jobs__add_stopped(pid, input);
        return 128 + WSTOPSIG(status);
    }
    return status;
}
static void exec__expand_alias_at(char *buf, usize cap, int word_offset)
{
    if (alias__count() == 0)
        return;
    char *next_buf = (char *)malloc(cap);
    if (!next_buf)
        return;
    char visited[8][64];
    int nvis = 0;
    int pos = word_offset;
    for (int depth = 0; depth < 8; depth++)
    {
        int i = pos;
        while (buf[i] == ' ' || buf[i] == '\t')
            i++;
        if (buf[i] == '\0' || buf[i] == '"' || buf[i] == '\'' || buf[i] == '\\')
            break;
        int start = i;
        while (buf[i] && buf[i] != ' ' && buf[i] != '\t' && i - start < 63)
        {
            if (buf[i] == '/' || buf[i] == '\\' || buf[i] == '=')
                goto done;
            i++;
        }
        int wlen = i - start;
        if (wlen <= 0 || wlen >= 63)
            break;
        char word[64];
        memcpy(word, buf + start, (usize)wlen);
        word[wlen] = '\0';
        bool is_seen = false;
        for (int v = 0; v < nvis; v++)
        {
            if (strcmp(visited[v], word) == 0)
            {
                is_seen = true;
                break;
            }
        }
        if (is_seen)
            break;
        const char *rep = alias__lookup(word);
        if (!rep)
            break;
        snprintf(visited[nvis++], sizeof(visited[0]), "%s", word);
        usize rlen = strlen(rep);
        snprintf(next_buf, cap, "%.*s%s%s", start, buf, rep, buf + i);
        snprintf(buf, cap, "%s", next_buf);
        if (rlen > 0 && (rep[rlen - 1] == ' ' || rep[rlen - 1] == '\t'))
        {
            pos = start + (int)rlen;
            nvis = 0;
        }
    }
done:
    free(next_buf);
}
static void exec__expand_aliases(char *buf, usize cap)
{
    if (alias__count() == 0)
        return;
    exec__expand_alias_at(buf, cap, 0);
    int i = 0;
    while (buf[i] == ' ' || buf[i] == '\t')
        i++;
    int start = i;
    while (buf[i] && buf[i] != ' ' && buf[i] != '\t')
        i++;
    if (i - start == 4 && strncmp(buf + start, "krnl", 4) == 0)
    {
        while (buf[i] == ' ' || buf[i] == '\t')
            i++;
        if (buf[i] == '-' && buf[i + 1] == '-' && (buf[i + 2] == ' ' || buf[i + 2] == '\t'))
        {
            i += 2;
            while (buf[i] == ' ' || buf[i] == '\t')
                i++;
        }
        if (buf[i] != '\0' && buf[i] != '-' && buf[i] != '/')
            exec__expand_alias_at(buf, cap, i);
    }
}
static void exec__print_unrecognized(const char *cmd)
{
    fprintf(stderr, "sh: %s: command not found\n", cmd);
}
static int exec__parse_raw_env_prefix(char **io_input, char *out_name, usize name_cap, char *out_val, usize val_cap)
{
    char *p = *io_input;
    while (*p == ' ' || *p == '\t')
        p++;
    if (!(isalpha((u8)*p) || *p == '_'))
        return -err_inval;
    char *s = p;
    while (isalnum((u8)*s) || *s == '_')
        s++;
    if (*s != '=')
        return -err_inval;
    usize nlen = (usize)(s - p);
    if (nlen == 0 || nlen >= name_cap)
        return -err_inval;
    memcpy(out_name, p, nlen);
    out_name[nlen] = '\0';
    s++;
    char *raw = (char *)malloc(SHELL_LINE_MAX);
    if (!raw)
        return -err_nomem;
    usize rpos = 0;
    const char *orig = s;
    int si = 0;
    while (orig[si])
    {
        char c = orig[si];
        if (c == ' ' || c == '\t')
            break;
        if (c == '\\' && orig[si + 1])
        {
            if (rpos + 2 < SHELL_LINE_MAX)
            {
                raw[rpos++] = orig[si++];
                raw[rpos++] = orig[si++];
            }
            else
                si += 2;
            continue;
        }
        if (c == '\'')
        {
            int start = si++;
            while (orig[si] && orig[si] != '\'')
                si++;
            if (orig[si] == '\'')
                si++;
            int take = si - start;
            if (rpos + (usize)take < SHELL_LINE_MAX)
            {
                memcpy(raw + rpos, orig + start, (usize)take);
                rpos += (usize)take;
            }
            continue;
        }
        if (c == '"')
        {
            int start = si;
            si = shell__skip_double_quote(orig, si);
            if (orig[si] == '"')
                si++;
            int take = si - start;
            if (rpos + (usize)take < SHELL_LINE_MAX)
            {
                memcpy(raw + rpos, orig + start, (usize)take);
                rpos += (usize)take;
            }
            continue;
        }
        if (c == '`')
        {
            int start = si++;
            while (orig[si] && orig[si] != '`')
            {
                if (orig[si] == '\\' && orig[si + 1])
                    si += 2;
                else
                    si++;
            }
            if (orig[si] == '`')
                si++;
            int take = si - start;
            if (rpos + (usize)take < SHELL_LINE_MAX)
            {
                memcpy(raw + rpos, orig + start, (usize)take);
                rpos += (usize)take;
            }
            continue;
        }
        if (c == '$' && orig[si + 1] == '(' && orig[si + 2] == '(')
        {
            int e = shell__find_arith_end(orig, si + 3);
            if (e >= 0)
            {
                int take = (e + 2) - si;
                if (rpos + (usize)take < SHELL_LINE_MAX)
                {
                    memcpy(raw + rpos, orig + si, (usize)take);
                    rpos += (usize)take;
                }
                si = e + 2;
                continue;
            }
        }
        if (c == '$' && orig[si + 1] == '(')
        {
            int e = shell__find_cmdsub_end(orig, si + 2);
            if (e >= 0)
            {
                int take = (e + 1) - si;
                if (rpos + (usize)take < SHELL_LINE_MAX)
                {
                    memcpy(raw + rpos, orig + si, (usize)take);
                    rpos += (usize)take;
                }
                si = e + 1;
                continue;
            }
        }
        if (c == '$' && orig[si + 1] == '{')
        {
            int e = shell__find_brace_end(orig, si + 2);
            if (e >= 0)
            {
                int take = (e + 1) - si;
                if (rpos + (usize)take < SHELL_LINE_MAX)
                {
                    memcpy(raw + rpos, orig + si, (usize)take);
                    rpos += (usize)take;
                }
                si = e + 1;
                continue;
            }
        }
        if (rpos + 1 < SHELL_LINE_MAX)
            raw[rpos++] = orig[si];
        si++;
    }
    s += si;
    raw[rpos] = '\0';
    shell__expand_word(raw, out_val, (int)val_cap);
    free(raw);
    while (*s == ' ' || *s == '\t')
        s++;
    *io_input = s;
    return 0;
}
bool shell__resolve_exec_path(const char *cmd, char *out_path, usize cap)
{
    if (!cmd || !cmd[0] || !out_path || cap < 4)
        return false;
    bool has_sep = false;
    for (int k = 0; cmd[k]; k++)
    {
        if (cmd[k] == '/')
        {
            has_sep = true;
            break;
        }
    }
    struct stat st;
    if (has_sep)
    {
        if (stat(cmd, &st) == 0 && !st.is_dir && !S_ISDIR(st.st_mode))
        {
            snprintf(out_path, cap, "%s", cmd);
            return true;
        }
        char try_elf[PATH_MAX];
        snprintf(try_elf, sizeof(try_elf), "%s.elf", cmd);
        if (stat(try_elf, &st) == 0 && !st.is_dir && !S_ISDIR(st.st_mode))
        {
            snprintf(out_path, cap, "%s", try_elf);
            return true;
        }
        return false;
    }
    const char *path_env = getenv("PATH");
    if (!path_env || path_env[0] == '\0')
        path_env = "/usr/bin:/bin:/System/Commands";
    char *path_buf = strdup(path_env);
    if (!path_buf)
        return false;
    char *dir = path_buf;
    bool is_found = false;
    while (*dir)
    {
        while (*dir == ' ' || *dir == ';' || *dir == ':')
            dir++;
        if (*dir == '\0')
            break;
        char *next = dir;
        while (*next && *next != ';')
        {
            if (*next == ':' && !is_exec_drive_colon(dir, next))
                break;
            next++;
        }
        char save = *next;
        *next = '\0';
        usize dlen = strlen(dir);
        while (dlen > 1 && dir[dlen - 1] == '/')
            dlen--;
        char dir_clean[PATH_MAX];
        if (dlen >= sizeof(dir_clean))
            dlen = sizeof(dir_clean) - 1;
        memcpy(dir_clean, dir, dlen);
        dir_clean[dlen] = '\0';
        const char *fmt_sep = (dlen == 1 && dir_clean[0] == '/') ? "" : "/";
        const char *exts[3] = {".elf", "", ".exe"};
        for (int ei = 0; ei < 3; ei++)
        {
            char cand[PATH_MAX];
            snprintf(cand, sizeof(cand), "%s%s%s%s", dir_clean, fmt_sep, cmd, exts[ei]);
            if (stat(cand, &st) == 0 && !st.is_dir && !S_ISDIR(st.st_mode))
            {
                snprintf(out_path, cap, "%s", cand);
                is_found = true;
                break;
            }
        }
        if (is_found || save == '\0')
            break;
        dir = next + 1;
    }
    free(path_buf);
    return is_found;
}
int shell__exec_external(char *input, bool is_bg)
{
    while (*input == ' ' || *input == '\t')
        input++;
    if (!*input)
        return 0;
    char cmd[PATH_MAX];
    int i = 0;
    if (input[0] == '"' || input[0] == '\'')
    {
        char q = input[0];
        int j = 1;
        while (input[j] && input[j] != q && i < PATH_MAX - 1)
            cmd[i++] = input[j++];
    }
    else
    {
        while (input[i] && input[i] != ' ' && input[i] != '\t' && i < PATH_MAX - 1)
        {
            cmd[i] = input[i];
            i++;
        }
    }
    cmd[i] = '\0';
    char exec_path[PATH_MAX];
    if (shell__resolve_exec_path(cmd, exec_path, sizeof(exec_path)))
        return exec__run_binary(exec_path, input, is_bg);
    exec__print_unrecognized(cmd);
    return 127;
}
int shell__exec_one(char *input)
{
    return shell__exec_one_ex(input, false);
}
static int exec__dispatch_expanded(char *input, bool is_bg)
{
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
    if (has_shell_funcs())
    {
        usize in_len = strlen(input);
        usize abuf_sz = in_len + 32;
        if (abuf_sz > SHELL_LINE_MAX)
            abuf_sz = SHELL_LINE_MAX;
        int arg_cap = (int)(in_len / 2) + 16;
        if (arg_cap < 64)
            arg_cap = 64;
        if (arg_cap > SHELL_MAX_ARGS)
            arg_cap = SHELL_MAX_ARGS;
        char *abuf = (char *)malloc(abuf_sz);
        char **av = (char **)malloc((usize)arg_cap * sizeof(char *));
        if (abuf && av)
        {
            int ac = shell__split_argv(input, abuf, abuf_sz, av, arg_cap);
            int fn_rc = 0;
            if (ac > 0 && shell__try_call_func(av[0], ac, av, &fn_rc))
            {
                free(abuf);
                free(av);
                return fn_rc;
            }
        }
        free(abuf);
        free(av);
    }
    char cmd[PATH_MAX];
    int i = 0;
    if (input[0] == '"' || input[0] == '\'')
    {
        char q = input[0];
        int j = 1;
        while (input[j] && input[j] != q && i < PATH_MAX - 1)
            cmd[i++] = input[j++];
    }
    else
    {
        while (input[i] && input[i] != ' ' && input[i] != '\t' && i < PATH_MAX - 1)
        {
            cmd[i] = input[i];
            i++;
        }
    }
    cmd[i] = '\0';
    bool has_sep = false;
    for (int k = 0; cmd[k]; k++)
    {
        if (cmd[k] == '/')
        {
            has_sep = true;
            break;
        }
    }
    int clen = (int)strlen(cmd);
    if (has_sep && clen > 3 && strcmp(cmd + clen - 3, ".sh") == 0)
    {
        int fd_s = open(cmd, 0);
        if (fd_s >= 0)
        {
            close(fd_s);
            if (is_bg)
            {
                usize slen = strlen(input) + 8;
                char *sh_cmd = (char *)malloc(slen);
                if (sh_cmd)
                {
                    snprintf(sh_cmd, slen, "shell %s", input);
                    int pid = spawn("/System/shell.elf", sh_cmd);
                    free(sh_cmd);
                    if (pid > 0)
                    {
                        jobs__add(pid, input);
                        return 0;
                    }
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
            char try_elf[PATH_MAX];
            snprintf(try_elf, sizeof(try_elf), "%s.elf", cmd);
            err = exec__run_binary(try_elf, input, is_bg);
        }
        if (err < 0)
        {
            exec__print_unrecognized(cmd);
            return 127;
        }
        return err;
    }
    const char *path_env = getenv("PATH");
    if (!path_env || path_env[0] == '\0')
        path_env = "/usr/bin:/bin:/System/Commands";
    char *path_buf = strdup(path_env);
    if (!path_buf)
        return 1;
    char *dir = path_buf;
    while (*dir)
    {
        while (*dir == ' ' || *dir == ';' || *dir == ':')
            dir++;
        if (*dir == '\0')
            break;
        char *next = dir;
        while (*next && *next != ';')
        {
            if (*next == ':' && !is_exec_drive_colon(dir, next))
                break;
            next++;
        }
        char save = *next;
        *next = '\0';
        usize dlen = strlen(dir);
        while (dlen > 1 && dir[dlen - 1] == '/')
            dlen--;
        char dir_clean[PATH_MAX];
        if (dlen >= sizeof(dir_clean))
            dlen = sizeof(dir_clean) - 1;
        memcpy(dir_clean, dir, dlen);
        dir_clean[dlen] = '\0';
        const char *fmt_sep = (dlen == 1 && dir_clean[0] == '/') ? "" : "/";
        char exec_path[PATH_MAX];
        const char *exts[3] = {"", ".elf", ".exe"};
        for (int ei = 0; ei < 3; ei++)
        {
            snprintf(exec_path, sizeof(exec_path), "%s%s%s%s", dir_clean, fmt_sep, actual_cmd, exts[ei]);
            int err = exec__run_binary(exec_path, input, is_bg);
            if (err >= 0)
            {
                free(path_buf);
                return err;
            }
        }
        if (save == '\0')
            break;
        dir = next + 1;
    }
    free(path_buf);
    exec__print_unrecognized(cmd);
    return 127;
}
static void exec__trace_cmd(const char *cmd)
{
    if (!is_shell_xtrace__ || !cmd || !cmd[0])
        return;
    const char *ps4 = getenv("PS4");
    fputs((ps4 && ps4[0]) ? ps4 : "+ ", stderr);
    for (int i = 0; cmd[i]; i++)
    {
        if (cmd[i] == SHELL_CTL_ESC && cmd[i + 1])
        {
            fputc(cmd[++i], stderr);
            continue;
        }
        if (cmd[i] == SHELL_CTL_DELIM)
        {
            fputc(' ', stderr);
            continue;
        }
        fputc(cmd[i], stderr);
    }
    fputc('\n', stderr);
    fflush(stderr);
}
static char *exec_scratch_pool__[5] = {NULL, NULL, NULL, NULL, NULL};
static bool is_exec_scratch_busy__ = false;
int shell__exec_one_ex(char *input, bool is_bg)
{
    if (!input || input[0] == '\0')
        return 0;
    bool is_using_pool = false;
    char *aliased = NULL;
    char *cmd_expanded = NULL;
    char *var_expanded = NULL;
    char *expanded = NULL;
    char *env_val = NULL;
    if (!is_exec_scratch_busy__)
    {
        bool is_pool_ok = true;
        for (int bi = 0; bi < 5; bi++)
        {
            if (!exec_scratch_pool__[bi])
                exec_scratch_pool__[bi] = (char *)malloc(SHELL_LINE_MAX);
            if (!exec_scratch_pool__[bi])
                is_pool_ok = false;
        }
        if (is_pool_ok)
        {
            is_exec_scratch_busy__ = true;
            is_using_pool = true;
            aliased = exec_scratch_pool__[0];
            cmd_expanded = exec_scratch_pool__[1];
            var_expanded = exec_scratch_pool__[2];
            expanded = exec_scratch_pool__[3];
            env_val = exec_scratch_pool__[4];
        }
    }
    if (!is_using_pool)
    {
        aliased = (char *)malloc(SHELL_LINE_MAX);
        cmd_expanded = (char *)malloc(SHELL_LINE_MAX);
        var_expanded = (char *)malloc(SHELL_LINE_MAX);
        expanded = (char *)malloc(SHELL_LINE_MAX);
        env_val = (char *)malloc(SHELL_LINE_MAX);
    }
    if (!aliased || !cmd_expanded || !var_expanded || !expanded || !env_val)
    {
        if (!is_using_pool)
        {
            free(aliased);
            free(cmd_expanded);
            free(var_expanded);
            free(expanded);
            free(env_val);
        }
        else
            is_exec_scratch_busy__ = false;
        return 1;
    }
    snprintf(aliased, SHELL_LINE_MAX, "%s", input);
    exec__expand_aliases(aliased, SHELL_LINE_MAX);
    char *raw_p = aliased;
    while (*raw_p == ' ' || *raw_p == '\t')
        raw_p++;
    if (*raw_p == '\0')
    {
        if (is_using_pool)
            is_exec_scratch_busy__ = false;
        else
        {
            free(aliased);
            free(cmd_expanded);
            free(var_expanded);
            free(expanded);
            free(env_val);
        }
        return 0;
    }
    struct saved_env
    {
        char name_[SHELL_VARNAME_MAX];
        char *old_val_;
        bool has_old_;
    };
    struct saved_env *saved = NULL;
    int nsaved = 0;
    int saved_cap = 0;
    enum cmd_path_display saved_disp = shell_path_disp__;
    bool is_policy_touched = false;
    bool has_policy_err = false;
    char ename[SHELL_VARNAME_MAX];
    has_shell_cmdsub__ = false;
    shell_cmdsub_rc__ = 0;
    has_shell_nounset_err__ = false;
    while (exec__parse_raw_env_prefix(&raw_p, ename, sizeof(ename), env_val, SHELL_LINE_MAX) == 0)
    {
        if (has_shell_nounset_err__)
        {
            has_policy_err = true;
            break;
        }
        if (nsaved >= saved_cap)
        {
            int ncap = (saved_cap > 0) ? (saved_cap * 2) : 16;
            struct saved_env *ns = (struct saved_env *)realloc(saved, (usize)ncap * sizeof(*ns));
            if (!ns)
            {
                has_policy_err = true;
                break;
            }
            saved = ns;
            saved_cap = ncap;
        }
        snprintf(saved[nsaved].name_, sizeof(saved[nsaved].name_), "%s", ename);
        const char *prev = getenv(ename);
        saved[nsaved].has_old_ = (prev != NULL);
        saved[nsaved].old_val_ = prev ? strdup(prev) : NULL;
        bool is_handled = false;
        bool is_ok = shell__apply_policy_var(ename, env_val, &is_handled);
        if (is_handled)
        {
            is_policy_touched = true;
            if (!is_ok)
                has_policy_err = true;
        }
        else if (shell__is_readonly(ename))
        {
            fprintf(stderr, "sh: %s: is read only\n", ename);
            has_policy_err = true;
        }
        else
        {
            setenv(ename, env_val, 1);
            if (strcmp(ename, "OPTIND") == 0)
                shell__reset_getopts();
        }
        nsaved++;
    }
    if (has_shell_nounset_err__)
        has_policy_err = true;
    int rc = has_policy_err ? 1 : (has_shell_cmdsub__ ? shell_cmdsub_rc__ : 0);
    if (*raw_p != '\0' && !has_policy_err)
    {
        shell__expand_braces(raw_p, cmd_expanded, SHELL_LINE_MAX);
        shell__expand_vars(cmd_expanded, var_expanded, SHELL_LINE_MAX);
        if (has_shell_nounset_err__)
        {
            rc = 1;
        }
        else
        {
            shell__expand_globs(var_expanded, expanded, SHELL_LINE_MAX);
            char *p = expanded;
            while (*p == ' ' || *p == '\t')
                p++;
            if (*p != '\0')
            {
                exec__trace_cmd(p);
                rc = exec__dispatch_expanded(p, is_bg);
            }
            else
            {
                rc = 0;
            }
        }
        for (int s = nsaved - 1; s >= 0; s--)
        {
            if (saved[s].has_old_ && saved[s].old_val_)
                setenv(saved[s].name_, saved[s].old_val_, 1);
            else
                unsetenv(saved[s].name_);
            free(saved[s].old_val_);
        }
        if (is_policy_touched)
        {
            shell_path_disp__ = saved_disp;
            shell__sync_path_policy_env();
        }
    }
    else
    {
        if (has_policy_err)
        {
            for (int s = nsaved - 1; s >= 0; s--)
            {
                if (saved[s].has_old_ && saved[s].old_val_)
                    setenv(saved[s].name_, saved[s].old_val_, 1);
                else
                    unsetenv(saved[s].name_);
                free(saved[s].old_val_);
            }
            if (is_policy_touched)
            {
                shell_path_disp__ = saved_disp;
                shell__sync_path_policy_env();
            }
        }
        else
        {
            for (int s = 0; s < nsaved; s++)
                free(saved[s].old_val_);
        }
    }
    free(saved);
    if (is_using_pool)
    {
        is_exec_scratch_busy__ = false;
    }
    else
    {
        free(aliased);
        free(cmd_expanded);
        free(var_expanded);
        free(expanded);
        free(env_val);
    }
    return rc;
}

// end