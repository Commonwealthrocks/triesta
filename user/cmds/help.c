// help.c
// last updated: 25/12/2026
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
    {NULL, NULL}};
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
        cmd__err("help", "no help topic found for '%s'; run 'help' for available commands", topic_raw);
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
    printf("commands\n");
    printf("type 'help <command>' or '<command> --help' for detailed usage\n\n");
    printf("files and navigation:\n");
    printf("  ls            list directory contents       dir           list dir contents (DOS)\n");
    printf("  tree          visualize directory tree      cp (copy)     copy files or directories\n");
    printf("  mv (ren/move) move or rename entries        rm (del)      remove files or directories\n");
    printf("  mkdir (md)    create directories            touch         create file or update times\n");
    printf("  which         locate command in PATH        df            show disk space usage\n");
    printf("  du            estimate file space usage     dd            convert and copy a file\n");
    printf("  sync          flush filesystem buffers      chkdsk        check filesystem integrity\n");
    printf("  ln            create links\n\n");
    printf("permissions, flags, and identity:\n");
    printf("  stat          inspect file mode and flags   attrib        view / edit flags (+R +I +A +H)\n");
    printf("  chmod         change permissions and flags  chown         change file owner and group\n");
    printf("  umask         get/set creation mode mask    id            show UID, GID, and user info\n");
    printf("  groups        print group memberships       whoami        show effective user name\n");
    printf("  amievil       check privilege elevation     su            switch user session\n");
    printf("  krnl          execute command as root       passwd        change account password\n");
    printf("  useradd       create user account           userdel       delete user account\n\n");
    printf("text and viewing:\n");
    printf("  cat (type)    print file contents           head          output first lines of input\n");
    printf("  tail          output last lines of input    grep          search text lines by pattern\n");
    printf("  wc            count lines, words, bytes     tee           split stdout to files\n");
    printf("  seq           print a sequence of numbers   paste         merge lines of files\n");
    printf("  rev           reverse lines characterwise   yes           output a string repeatedly\n");
    printf("  base64        encode or decode base64       hexdump       display data in hex and ASCII\n");
    printf("  sha256sum     compute/check SHA-256 hashes\n\n");
    printf("processes, system, and network:\n");
    printf("  ps            list running processes        kill          send signal / terminate PID\n");
    printf("  timeout       run command with time limit   service       manage system services\n");
    printf("  uname         print kernel and machine info arch          print machine architecture\n");
    printf("  nproc         print available CPU count     cpuinfo       display CPU features (lscpu)\n");
    printf("  free          display system memory usage   uptime        show how long system ran\n");
    printf("  sysinfo       system hardware and memory    console       inspect/configure fb console\n");
    printf("  date          show system date and RTC time time          show time or benchmark cmd\n");
    printf("  sleep         delay for duration            env           run with modified environment\n");
    printf("  ipconfig      network interface config      host          DNS hostname lookup\n");
    printf("  fetch         HTTP/HTTPS transfer           shutdown      power off or reboot system\n\n");
    printf("shell builtins and aliases:\n");
    printf("  cd / pwd      change or print working dir   pushd / popd  navigate directory stack\n");
    printf("  dirs          show directory stack          export / set  manage environment variables\n");
    printf("  alias/unalias manage command aliases        source / call run script in current shell\n");
    printf("  reload        re-read .shellrc defaults     jobs / fg     manage background jobs\n");
    printf("  wait          wait for background jobs      cls (clear)   clear terminal screen\n");
    printf("  echo          print text to stdout          man           alias for help\n");
    printf("  exit          exit current shell session\n\n");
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
        static const char *const usage[] = {
            "help [command]",
            "man [command]"};
        static const struct cmd_opt_doc opts[] = {{"-h, --help", "display this help and exit"}};
        static const struct cmd_help_spec spec = {"help", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
        cmd__print_help(&spec);
        return 0;
    }
    return show_help_file(argv[1]);
}

// end