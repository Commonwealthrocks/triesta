// help.c
// last updated: 17/11/2026
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <triesta_types.h>
#include <unistd.h>
#include "cmd_common.h"
struct topic_alias
{
    const char *alias_;
    const char *target_;
};
static const struct topic_alias help_aliases__[] = {
    {"dir", "ls"},
    {"type", "cat"},
    {"copy", "cp"},
    {"del", "rm"},
    {"erase", "rm"},
    {"rmdir", "rm"},
    {"ren", "mv"},
    {"move", "mv"},
    {"md", "mkdir"},
    {"clear", "cls"},
    {"lscpu", "cpuinfo"},
    {"ifconfig", "ipconfig"},
    {"nslookup", "host"},
    {"curl", "fetch"},
    {"wget", "fetch"},
    {"taskkill", "kill"},
    {"tasklist", "ps"},
    {"checkdisk", "chkdsk"},
    {"poweroff", "shutdown"},
    {"reboot", "shutdown"},
    {"amievil?", "amievil"},
    {"man", "help"},
    {NULL, NULL}
};
static void normalize_topic(const char *in, char *out_buf, usize cap)
{
    usize i = 0;
    while (in[i] && i + 1 < cap)
    {
        char c = in[i];
        if (c >= 'A' && c <= 'Z')
            c = (char)(c + ('a' - 'A'));
        out_buf[i] = c;
        i++;
    }
    out_buf[i] = '\0';
    usize len = strlen(out_buf);
    if (len > 4 && strcmp(out_buf + len - 4, ".elf") == 0)
        out_buf[len - 4] = '\0';
    for (usize a = 0; help_aliases__[a].alias_ != NULL; a++)
    {
        if (strcmp(out_buf, help_aliases__[a].alias_) == 0)
        {
            snprintf(out_buf, cap, "%s", help_aliases__[a].target_);
            break;
        }
    }
}
static int show_help_file(const char *topic_raw)
{
    char topic[64];
    normalize_topic(topic_raw, topic, sizeof(topic));
    char path[128];
    snprintf(path, sizeof(path), "/System/Help/%s.txt", topic);
    int fd = open(path, O_RDONLY);
    if (fd < 0)
    {
        printf("help: no help topic found for '%s'; run 'help' for available commands.\n\n", topic_raw);
        return 1;
    }
    char buf[4096];
    int total = 0;
    int last_char = '\n';
    int n;
    while ((n = read(fd, buf, sizeof(buf) - 1)) > 0)
    {
        buf[n] = '\0';
        total += n;
        last_char = (u8)buf[n - 1];
        fwrite(buf, 1, (usize)n, stdout);
    }
    close(fd);
    if (total > 0 && last_char != '\n')
        putchar('\n');
    return 0;
}
static void print_overview(void)
{
    printf("\033[1;36mCommands\033[0m\n");
    printf("Type \033[32mhelp <command>\033[0m (or \033[32m<command> --help\033[0m / \033[32m/?\033[0m) for detailed usage.\n\n");
    printf("\033[1;33mFiles n' navigation\033[0m\n");
    printf("  ls (dir)      List directory contents       tree          Visualize directory tree\n");
    printf("  cp (copy)     Copy files or directories     mv (ren/move) Move or rename entries\n");
    printf("  rm (del)      Remove files or directories   mkdir (md)    Create directories\n");
    printf("  touch         Create file / update times    which         Locate command in PATH\n");
    printf("  df            Show disk space usage         chkdsk        Check filesystem integrity\n\n");
    printf("\033[1;33mPermissions, flags n' identity\033[0m\n");
    printf("  stat          Inspect file mode & flags     attrib        View/edit flags (+R +I +A +H)\n");
    printf("  chmod         Change permissions & flags    chown         Change file owner and group\n");
    printf("  umask         Get/set creation mode mask    id            Show UID, GID, and user info\n");
    printf("  whoami        Show effective user name      amievil       Check privilege elevation\n");
    printf("  su            Switch user session           krnl          Execute command as root\n");
    printf("  passwd        Change account password       useradd       Create user account\n");
    printf("  userdel       Delete user account\n\n");
    printf("\033[1;33mText, viewing n' editing\033[0m\n");
    printf("  cat (type)    Print file contents           edit          Terminal text editor\n");
    printf("  head          Output first lines of input   tail          Output last lines of input\n");
    printf("  grep          Search text lines by pattern  wc            Count lines, words, bytes\n");
    printf("  tee           Split stdout to files         hexdump       Inspect file bytes in hex\n\n");
    printf("\033[1;33mProcesses, system n' network\033[0m\n");
    printf("  ps            List running processes        kill          Send signal / terminate PID\n");
    printf("  service       Manage system services        uname         Print kernel and machine info\n");
    printf("  cpuinfo       Display CPU features (lscpu)  sysinfo       System hardware & memory card\n");
    printf("  date          Show system date & RTC time   time          Show time or benchmark command\n");
    printf("  sleep         Delay for duration            env           Run with modified environment\n");
    printf("  ipconfig      Network interface configuration host        DNS hostname lookup\n");
    printf("  fetch         HTTP/HTTPS transfer           shutdown      Power off or reboot system\n\n");
    printf("\033[1;33mShell builtins n' aliases\033[0m\n");
    printf("  cd / pwd      Change or print working dir   export / set  Manage environment variables\n");
    printf("  alias         Define command aliases        jobs / fg     Manage background jobs\n");
    printf("  wait          Wait for background jobs      cls (clear)   Clear terminal screen\n");
    printf("  echo          Print text to stdout          man           Alias for help\n");
    printf("  exit          Exit current shell session\n\n");
}
int main(int argc, char **argv)
{
    if (argc < 2)
    {
        print_overview();
        return 0;
    }
    if (is_help_flag(argv[1]))
    {
        printf("Usage: help [command]\n");
        printf("Display the TriestaOS command reference or detailed help for a topic.\n\n");
        printf("Aliases: man\n\n");
        return 0;
    }
    return show_help_file(argv[1]);
}

// end