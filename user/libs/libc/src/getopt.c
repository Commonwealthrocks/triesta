// getopt.c
// last updated: 17/11/2026
#include <getopt.h>
#include <stdio.h>
#include <string.h>
#include <triesta_types.h>
char *optarg = NULL;
int optind = 1;
int opterr = 1;
int optopt = '?';
static int optpos__ = 1;
int getopt(int argc, char *const argv[], const char *optstring)
{
    return getopt_long(argc, argv, optstring, NULL, NULL);
}
static int getopt_long_impl(int argc, char *const argv[], const char *optstring, const struct option *longopts, int *out_longindex, bool is_long_only)
{
    optarg = NULL;
    if (optind == 0)
    {
        optind = 1;
        optpos__ = 1;
    }
    if (optind >= argc || !argv[optind])
        return -1;
    const char *arg = argv[optind];
    if (arg[0] != '-' || arg[1] == '\0')
        return -1;
    if (arg[1] == '-' && arg[2] == '\0')
    {
        optind++;
        optpos__ = 1;
        return -1;
    }
    bool is_double_dash = (arg[1] == '-');
    if (longopts && (is_double_dash || (is_long_only && arg[1] != '\0')))
    {
        const char *name = is_double_dash ? (arg + 2) : (arg + 1);
        const char *eq = strchr(name, '=');
        usize namelen = eq ? (usize)(eq - name) : strlen(name);
        int match_idx = -1;
        bool is_ambiguous = false;
        bool is_exact = false;
        for (int i = 0; longopts[i].name != NULL; i++)
        {
            usize olen = strlen(longopts[i].name);
            if (strncmp(longopts[i].name, name, namelen) == 0)
            {
                if (olen == namelen)
                {
                    match_idx = i;
                    is_exact = true;
                    is_ambiguous = false;
                    break;
                }
                if (match_idx < 0)
                    match_idx = i;
                else
                    is_ambiguous = true;
            }
        }
        if (match_idx >= 0 && !is_ambiguous && (is_exact || is_double_dash))
        {
            if (out_longindex)
                *out_longindex = match_idx;
            const struct option *opt = &longopts[match_idx];
            optind++;
            optpos__ = 1;
            if (opt->has_arg == required_argument)
            {
                if (eq)
                    optarg = (char *)(eq + 1);
                else if (optind < argc)
                    optarg = argv[optind++];
                else
                {
                    if (opterr && optstring && optstring[0] != ':')
                        fprintf(stderr, "%s: option '--%s' requires an argument\n", argv[0], opt->name);
                    optopt = opt->val;
                    return (optstring && optstring[0] == ':') ? ':' : '?';
                }
            }
            else if (opt->has_arg == optional_argument)
            {
                if (eq)
                    optarg = (char *)(eq + 1);
            }
            else if (eq)
            {
                if (opterr && optstring && optstring[0] != ':')
                    fprintf(stderr, "%s: option '--%s' doesn't allow an argument\n", argv[0], opt->name);
                optopt = opt->val;
                return '?';
            }
            if (opt->flag)
            {
                *opt->flag = opt->val;
                return 0;
            }
            return opt->val;
        }
        if (is_double_dash)
        {
            optind++;
            optpos__ = 1;
            optopt = 0;
            if (opterr && (!optstring || optstring[0] != ':'))
                fprintf(stderr, "%s: unrecognized option '%s'\n", argv[0], arg);
            return '?';
        }
    }
    int c = (u8)arg[optpos__];
    const char *p = optstring ? strchr(optstring, c) : NULL;
    if (!p || c == ':')
    {
        optopt = c;
        if (arg[++optpos__] == '\0')
        {
            optind++;
            optpos__ = 1;
        }
        if (opterr && (!optstring || optstring[0] != ':'))
            fprintf(stderr, "%s: invalid option -- '%c'\n", argv[0], c);
        return '?';
    }
    if (p[1] == ':')
    {
        if (arg[optpos__ + 1] != '\0')
        {
            optarg = (char *)(arg + optpos__ + 1);
            optind++;
            optpos__ = 1;
        }
        else if (p[2] == ':')
        {
            optarg = NULL;
            optind++;
            optpos__ = 1;
        }
        else if (optind + 1 < argc)
        {
            optarg = argv[++optind];
            optind++;
            optpos__ = 1;
        }
        else
        {
            optopt = c;
            optind++;
            optpos__ = 1;
            if (opterr && optstring[0] != ':')
                fprintf(stderr, "%s: option requires an argument -- '%c'\n", argv[0], c);
            return (optstring[0] == ':') ? ':' : '?';
        }
    }
    else
    {
        if (arg[++optpos__] == '\0')
        {
            optind++;
            optpos__ = 1;
        }
    }
    return c;
}
int getopt_long(int argc, char *const argv[], const char *optstring, const struct option *longopts, int *longindex)
{
    return getopt_long_impl(argc, argv, optstring, longopts, longindex, false);
}
int getopt_long_only(int argc, char *const argv[], const char *optstring, const struct option *longopts, int *longindex)
{
    return getopt_long_impl(argc, argv, optstring, longopts, longindex, true);
}

// end