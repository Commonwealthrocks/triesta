// chmod.c
// last updated: 26/12/2026
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <triesta_types.h>
#include <unistd.h>
#include "cmd_common.h"
static void print_help(void)
{
    static const char *const usage[] = {
        "chmod [options] <octal | symbolic> <file...>",
        "chmod [options] --flags=<spec> [mode] <file...>"};
    static const struct cmd_opt_doc opts[] = {
        {"-R, -r", "change files and directories recursively"},
        {"-v", "output a diagnostic for every file processed"},
        {"-c", "report only when a change is made"},
        {"--flags=<spec>", "also update inode flags (ex +r,-h,+i)"},
        {"-h, --help", "display this help and exit"}};
    static const struct cmd_help_spec spec = {"chmod", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
    cmd__print_help(&spec);
}
static int parse_octal_mode(const char *str, u32 *out_mode)
{
    if (!str || !*str)
        return -err_inval;
    u32 val = 0;
    for (int i = 0; str[i]; i++)
    {
        if (str[i] < '0' || str[i] > '7')
            return -err_inval;
        val = (val << 3) | (u32)(str[i] - '0');
    }
    if (val > 07777U)
        return -err_inval;
    *out_mode = val;
    return 0;
}
static int apply_sym_mode(const char *spec, u32 cur_mode, bool is_dir, u32 *out_mode)
{
    if (!spec || !*spec)
        return -err_inval;
    u32 mode = cur_mode & 07777U;
    const char *p = spec;
    while (*p)
    {
        // bit 0:u, bit 1:g, bit 2:o
        u32 who = 0;
        bool has_who = false;
        while (*p == 'u' || *p == 'g' || *p == 'o' || *p == 'a')
        {
            has_who = true;
            if (*p == 'u')
                who |= 1;
            else if (*p == 'g')
                who |= 2;
            else if (*p == 'o')
                who |= 4;
            else
                who |= 7;
            p++;
        }
        if (!has_who)
            who = 7;
        if (*p != '+' && *p != '-' && *p != '=')
            return -err_inval;
        while (*p == '+' || *p == '-' || *p == '=')
        {
            char op = *p++;
            u32 perm_bits = 0;
            u32 special_bits = 0;
            while (*p && *p != ',' && *p != '+' && *p != '-' && *p != '=')
            {
                switch (*p)
                {
                case 'r':
                    perm_bits |= 4;
                    break;
                case 'w':
                    perm_bits |= 2;
                    break;
                case 'x':
                    perm_bits |= 1;
                    break;
                case 'X':
                    if (is_dir || (cur_mode & 0111U))
                        perm_bits |= 1;
                    break;
                case 's':
                    if (who & 1)
                        special_bits |= 04000;
                    if (who & 2)
                        special_bits |= 02000;
                    break;
                case 't':
                    special_bits |= 01000;
                    break;
                default:
                    return -err_inval;
                }
                p++;
            }
            u32 expanded = 0;
            if (who & 1)
                expanded |= (perm_bits << 6);
            if (who & 2)
                expanded |= (perm_bits << 3);
            if (who & 4)
                expanded |= perm_bits;
            expanded |= special_bits;
            if (op == '+')
                mode |= expanded;
            else if (op == '-')
                mode &= ~expanded;
            else
            {
                u32 clr = 0;
                if (who & 1)
                    clr |= 00700 | 04000;
                if (who & 2)
                    clr |= 00070 | 02000;
                if (who & 4)
                    clr |= 00007;
                if (who == 7)
                    clr |= 01000;
                mode = (mode & ~clr) | expanded;
            }
        }
        if (*p == ',')
        {
            p++;
            if (!*p)
                return -err_inval;
        }
        else if (*p != '\0')
            return -err_inval;
    }
    *out_mode = mode & 07777U;
    return 0;
}
static int parse_flag_spec(const char *spec, u32 *out_add, u32 *out_clr)
{
    if (!spec || !*spec)
        return -err_inval;
    const char *p = spec;
    char op = '+';
    while (*p)
    {
        if (*p == '+' || *p == '-')
        {
            op = *p++;
            continue;
        }
        if (*p == ',')
        {
            p++;
            continue;
        }
        u32 bit = 0;
        switch (*p)
        {
        case 'r':
        case 'R':
            bit = TRIESTA_FL_READONLY;
            break;
        case 'i':
        case 'I':
            bit = TRIESTA_FL_IMMUTABLE;
            break;
        case 'a':
        case 'A':
            bit = TRIESTA_FL_APPEND;
            break;
        case 'h':
        case 'H':
            bit = TRIESTA_FL_HIDDEN;
            break;
        case 's':
        case 'S':
            bit = TRIESTA_FL_SYSTEM;
            break;
        case 'd':
        case 'D':
            bit = TRIESTA_FL_NODUMP;
            break;
        default:
            return -err_inval;
        }
        if (op == '+')
            *out_add |= bit;
        else
            *out_clr |= bit;
        p++;
    }
    return 0;
}
static struct cmd_dir_guard chmod_guard__;
static int apply_chmod(const char *path, bool is_octal, u32 octal_mode, const char *sym_spec, bool has_flags, u32 add_fl, u32 clr_fl, bool is_recursive, bool is_verbose, bool is_changes)
{
    struct stat st;
    int fd = -1;
    if (is_recursive)
    {
        fd = open(path, O_RDONLY | O_NOFOLLOW);
        if (fd < 0)
        {
            if (errno == ELOOP)
                return 0;
            if (lstat(path, &st) != 0)
            {
                cmd__err_errno_line("chmod", errno, "cannot access '%s'", path);
                return 1;
            }
            if (S_ISLNK(st.mode))
                return 0;
        }
        else if (fstat(fd, &st) != 0)
        {
            int se = errno;
            close(fd);
            cmd__err_errno_line("chmod", se, "cannot access '%s'", path);
            return 1;
        }
    }
    else if (stat(path, &st) != 0)
    {
        cmd__err_errno_line("chmod", errno, "cannot access '%s'", path);
        return 1;
    }
    int ret = 0;
    u32 old_mode = st.mode & 07777U;
    u32 target_mode = old_mode;
    if (is_octal)
        target_mode = octal_mode;
    else if (sym_spec)
    {
        if (apply_sym_mode(sym_spec, old_mode, st.is_dir != 0, &target_mode) != 0)
        {
            if (fd >= 0)
                close(fd);
            cmd__err_line("chmod", "invalid mode '%s'", sym_spec);
            return 1;
        }
    }
    if (is_octal || sym_spec)
    {
        int cres = (fd >= 0) ? fchmod(fd, (mode_t)target_mode) : chmod(path, (mode_t)target_mode);
        if (cres < 0)
        {
            cmd__err_errno_line("chmod", errno, "changing permissions of '%s'", path);
            ret = 1;
        }
        else
        {
            char cur_str[12], new_str[12];
            cmd__fmt_mode(old_mode, st.is_dir != 0, cur_str);
            cmd__fmt_mode(target_mode, st.is_dir != 0, new_str);
            if (old_mode != target_mode)
            {
                if (is_verbose || is_changes)
                    cmd__info_line("chmod", "mode of '%s' changed from %04o (%s) to %04o (%s)", path, old_mode, cur_str, target_mode, new_str);
            }
            else if (is_verbose)
                cmd__info_line("chmod", "mode of '%s' retained as %04o (%s)", path, old_mode, cur_str);
        }
    }
    if (fd >= 0)
        close(fd);
    if (has_flags)
    {
        u32 cur_fl = 0;
        if (getflags(path, &cur_fl) != 0)
        {
            cmd__err_errno_line("chmod", errno, "reading flags of '%s'", path);
            ret = 1;
        }
        else
        {
            u32 next_fl = (cur_fl | add_fl) & ~clr_fl;
            if (setflags(path, next_fl) != 0)
            {
                cmd__err_errno_line("chmod", errno, "updating flags of '%s'", path);
                ret = 1;
            }
            else if (is_verbose || (is_changes && next_fl != cur_fl))
            {
                char fbuf[16];
                cmd__fmt_flags_short(next_fl, fbuf, sizeof(fbuf));
                cmd__info_line("chmod", "flags of '%s' set to [%s]", path, fbuf);
            }
        }
    }
    if (is_recursive && st.is_dir && !cmd__is_drives_root_dir(path) &&
        cmd__walk_enter(&chmod_guard__, path, false))
    {
        int count = 0;
        struct tin_dirent *entries = cmd__alloc_readdir("chmod", path, 1024, &count, &ret);
        if (entries)
        {
            for (int i = 0; i < count; i++)
            {
                if (strcmp(entries[i].name, ".") == 0 || strcmp(entries[i].name, "..") == 0 || strcmp(entries[i].name, "lost+found") == 0)
                    continue;
                char subpath[PATH_MAX];
                cmd__join_path(subpath, sizeof(subpath), path, entries[i].name);
                if (apply_chmod(subpath, is_octal, octal_mode, sym_spec, has_flags, add_fl, clr_fl, is_recursive, is_verbose, is_changes) != 0)
                    ret = 1;
            }
            free(entries);
        }
        cmd__walk_leave(&chmod_guard__);
    }
    return ret;
}
int main(int argc, char **argv)
{
    bool is_recursive = false;
    bool is_verbose = false;
    bool is_changes = false;
    bool is_end_opts = false;
    bool has_flags = false;
    u32 add_fl = 0, clr_fl = 0;
    const char *mode_str = NULL;
    const char **files = (const char **)malloc(sizeof(char *) * (usize)(argc > 1 ? argc : 1));
    if (!files)
    {
        cmd__err_errno("chmod", ENOMEM, "out of memory");
        return 1;
    }
    int num_files = 0;
    for (int i = 1; i < argc; i++)
    {
        char *arg = argv[i];
        if (!is_end_opts && strcmp(arg, "--") == 0)
        {
            is_end_opts = true;
            continue;
        }
        if (!is_end_opts)
        {
            if (is_help_flag(arg))
            {
                print_help();
                return 0;
            }
            if (arg[0] == '-' && arg[1] != '\0' && arg[1] != '-')
            {
                bool r = is_recursive, v = is_verbose, c = is_changes, ok = true;
                for (int j = 1; arg[j]; j++)
                {
                    if (arg[j] == 'R' || arg[j] == 'r')
                        r = true;
                    else if (arg[j] == 'v')
                        v = true;
                    else if (arg[j] == 'c')
                        c = true;
                    else
                    {
                        ok = false;
                        break;
                    }
                }
                if (ok)
                {
                    is_recursive = r;
                    is_verbose = v;
                    is_changes = c;
                    continue;
                }
            }
            if (strncmp(arg, "--flags=", 8) == 0)
            {
                if (parse_flag_spec(arg + 8, &add_fl, &clr_fl) != 0)
                {
                    cmd__err("chmod", "invalid flags '%s'", arg + 8);
                    return 1;
                }
                has_flags = true;
                continue;
            }
        }
        if (!mode_str && !has_flags)
            mode_str = arg;
        else if (!mode_str && has_flags)
        {
            u32 dummy_o = 0, dummy_m = 0;
            if (parse_octal_mode(arg, &dummy_o) == 0 || apply_sym_mode(arg, 0644, false, &dummy_m) == 0)
                mode_str = arg;
            else
                files[num_files++] = arg;
        }
        else
            files[num_files++] = arg;
    }
    if ((!mode_str && !has_flags) || num_files == 0)
    {
        free(files);
        cmd__usage_err("chmod", "missing operand");
        return 1;
    }
    bool is_octal = false;
    u32 octal_mode = 0;
    if (mode_str)
    {
        if (parse_octal_mode(mode_str, &octal_mode) == 0)
            is_octal = true;
        else
        {
            u32 test_m = 0;
            if (apply_sym_mode(mode_str, 0644U, false, &test_m) != 0)
            {
                cmd__err("chmod", "invalid mode '%s'", mode_str);
                return 1;
            }
        }
    }
    int ret = 0;
    for (int i = 0; i < num_files; i++)
    {
        if (apply_chmod(files[i], is_octal, octal_mode, is_octal ? NULL : mode_str, has_flags, add_fl, clr_fl, is_recursive, is_verbose, is_changes) != 0)
            ret = 1;
    }
    if (ret == 0 && is_verbose)
        printf("\n");
    if (ret != 0)
        fprintf(stderr, "\n");
    return ret;
}

// end