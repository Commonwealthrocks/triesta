// procfs.c
// last updated: 27/12/2026
#include "procfs_internal.h"
#include "posix/errno.h"
#include "core/klog.h"
#include "core/lock.h"
#include "core/task_internal.h"
#include "dlib/string.h"
#include "mm/heap.h"
struct proc_file_data
{
    char *buf_;
    u32 len_;
};
void proc__itoa(u64 num, char *out_str, int base)
{
    char temp[64];
    int i = 0;
    if (num == 0)
    {
        out_str[0] = '0';
        out_str[1] = '\0';
        return;
    }
    while (num != 0)
    {
        u64 rem = num % (u64)base;
        temp[i++] = (char)((rem > 9) ? (rem - 10) + 'a' : rem + '0');
        num /= (u64)base;
    }
    int j = 0;
    while (i > 0)
        out_str[j++] = temp[--i];
    out_str[j] = '\0';
}
int proc__buf_ensure(struct proc_buf *pb, u32 extra)
{
    if (!pb)
        return -err_inval;
    u32 needed = pb->len_ + extra + 1;
    if (needed <= pb->cap_)
        return 0;
    if (needed > (1024U * 1024U))
        return -err_nomem;
    u32 new_cap = pb->cap_ ? pb->cap_ : 1024U;
    while (new_cap < needed)
    {
        if (new_cap >= (512U * 1024U))
        {
            new_cap = needed;
            break;
        }
        new_cap *= 2U;
    }
    char *nb = (char *)malloc_kern(new_cap);
    if (!nb)
        return -err_nomem;
    if (pb->data_ && pb->len_ > 0)
        memcpy(nb, pb->data_, pb->len_);
    nb[pb->len_] = '\0';
    if (pb->data_)
        mfree_kern(pb->data_);
    pb->data_ = nb;
    pb->cap_ = new_cap;
    return 0;
}
void proc__buf_append(struct proc_buf *pb, const char *s)
{
    if (!pb || !s)
        return;
    u32 slen = (u32)strlen(s);
    if (proc__buf_ensure(pb, slen) != 0)
        return;
    memcpy(pb->data_ + pb->len_, s, slen);
    pb->len_ += slen;
    pb->data_[pb->len_] = '\0';
}
void proc__buf_append_num(struct proc_buf *pb, u64 num, int base)
{
    char tmp[32];
    proc__itoa(num, tmp, base);
    proc__buf_append(pb, tmp);
}
static int proc__atoi(const char *s, int *out_val)
{
    if (!s || !s[0] || !out_val)
        return -err_inval;
    u64 val = 0;
    for (int i = 0; s[i]; i++)
    {
        if (s[i] < '0' || s[i] > '9')
            return -err_inval;
        val = val * 10 + (u64)(s[i] - '0');
        if (val > 0x7FFFFFFFUL)
            return -err_range;
    }
    if (val == 0)
        return -err_inval;
    *out_val = (int)val;
    return 0;
}
char proc__state_char(int state, bool is_stopped)
{
    if (is_stopped && state != _task_dead)
        return 'T';
    switch (state)
    {
    case _task_running:
        return 'R';
    case _task_sleeping:
        return 'S';
    case _task_waiting:
        return 'S';
    case _task_blocked:
        return 'D';
    case _task_dead:
        return 'Z';
    default:
        return '?';
    }
}
void proc__snap_task(int pid, struct proc_task_snap *out_snap)
{
    memset(out_snap, 0, sizeof(*out_snap));
    if (pid <= 0)
        return;
    extern struct task *task_queue__;
    irq_flags_t flags;
    spin_lock_irqsave(&global_task_lock__, &flags);
    if (task_queue__)
    {
        struct task *t = task_queue__;
        do
        {
            if (t->pid_ == pid)
            {
                out_snap->is_found_ = true;
                out_snap->pid_ = t->pid_;
                out_snap->ppid_ = t->ppid_;
                out_snap->pgid_ = t->pgid_;
                out_snap->sid_ = t->sid_;
                out_snap->state_ = t->state_;
                out_snap->is_stopped_ = t->is_stopped_;
                out_snap->assigned_cpu_ = t->assigned_cpu_;
                out_snap->uid_ = t->uid_;
                out_snap->gid_ = t->gid_;
                out_snap->euid_ = t->euid_;
                out_snap->suid_ = t->suid_;
                out_snap->cr3_ = t->cr3_;
                out_snap->kern_stack_ = t->kernel_stack_;
                out_snap->heap_end_ = task__heap_end(t);
                out_snap->is_ring3_ = t->is_ring3_ != 0;
                strncpy(out_snap->cmdline_, t->cmdline_, sizeof(out_snap->cmdline_) - 1);
                out_snap->cmdline_[sizeof(out_snap->cmdline_) - 1] = '\0';
                strncpy(out_snap->exe_path_, t->exe_path_, 255);
                out_snap->exe_path_[255] = '\0';
                strncpy(out_snap->username_, t->username_, 31);
                out_snap->username_[31] = '\0';
                strncpy(out_snap->cwd_, t->cwd_, 255);
                out_snap->cwd_[255] = '\0';
                break;
            }
            t = t->global_next_;
        } while (t && t != task_queue__);
    }
    spin_unlock_irqrestore(&global_task_lock__, flags);
}
static int proc__node_read(struct vfs_node *node, u64 off, u32 sz, u8 *out_buf)
{
    if (!node || !node->ptr_)
        return -err_inval;
    struct proc_file_data *data = (struct proc_file_data *)node->ptr_;
    if (off >= data->len_)
        return 0;
    u32 to_copy = sz;
    if (off + to_copy > data->len_)
        to_copy = data->len_ - (u32)off;
    memcpy(out_buf, data->buf_ + off, to_copy);
    return (int)to_copy;
}
static void proc__node_close(struct vfs_node *node)
{
    if (node && node->ptr_)
    {
        struct proc_file_data *data = (struct proc_file_data *)node->ptr_;
        if (data->buf_)
            mfree_kern(data->buf_);
        mfree_kern(data);
        node->ptr_ = 0;
    }
}
static int proc__mount(int drive, struct vfs_mount *mount)
{
    (void)drive;
    (void)mount;
    return 0;
}
static int proc__parse_pid_path(const char *name, int *out_pid, const char **out_sub)
{
    if (!name || !name[0] || !out_pid || !out_sub)
        return -err_inval;
    const char *slash = name;
    while (*slash && *slash != '/')
        slash++;
    int comp_len = (int)(slash - name);
    if (comp_len <= 0 || comp_len >= 32)
        return -err_inval;
    char comp[32];
    memcpy(comp, name, (u64)comp_len);
    comp[comp_len] = '\0';
    int pid = -1;
    if (strcmp(comp, "self") == 0)
        pid = cur_task ? cur_task->pid_ : -1;
    else if (proc__atoi(comp, &pid) != 0)
        return -err_noent;
    if (pid <= 0)
        return -err_noent;
    *out_pid = pid;
    if (*slash == '/')
        slash++;
    *out_sub = slash;
    return 0;
}
static int proc__open_node(struct vfs_mount *mount, const char *path, int flags, struct vfs_node **out_node)
{
    (void)mount;
    if (!path || !out_node)
        return -err_inval;
    const char *name = path;
    while (name[0] == '/')
        name++;
    if (name[0] == '\0')
    {
        if (flags & (O_WRONLY | O_RDWR | O_CREAT | O_TRUNC | O_APPEND))
            return -err_isdir;
        struct vfs_node *dnode = (struct vfs_node *)malloc_kern(sizeof(struct vfs_node));
        if (!dnode)
            return -err_nomem;
        memset(dnode, 0, sizeof(*dnode));
        strcpy(dnode->name_, "/");
        dnode->mode_ = 0040555U;
        dnode->refcount_ = 1;
        *out_node = dnode;
        return 0;
    }
    if (flags & (O_WRONLY | O_RDWR | O_CREAT | O_TRUNC | O_APPEND))
        return -err_acces;
    char *content = 0;
    u32 len = 0;
    u32 mode = 0100444;
    u32 uid = 0;
    u32 gid = 0;
    int open_err = -err_nomem;
    if (strcmp(name, "meminfo") == 0)
        content = proc__gen_meminfo(&len);
    else if (strcmp(name, "cpuinfo") == 0)
        content = proc__gen_cpuinfo(&len);
    else if (strcmp(name, "current") == 0)
        content = proc__gen_current(&len);
    else if (strcmp(name, "tasks") == 0)
        content = proc__gen_tasks(&len);
    else if (strcmp(name, "version") == 0)
        content = proc__gen_version(&len);
    else if (strcmp(name, "uptime") == 0)
        content = proc__gen_uptime(&len);
    else if (strcmp(name, "mounts") == 0)
        content = proc__gen_mounts(&len);
    else if (strcmp(name, "console") == 0)
        content = proc__gen_console(&len);
    else if (strcmp(name, "kmsg") == 0)
    {
        if (cur_task && cur_task->is_ring3_ && cur_task->euid_ != 0)
            return -err_acces;
        mode = 0100400;
        content = klog__snapshot(&len);
    }
    else
    {
        int pid = -1;
        const char *sub = "";
        if (proc__parse_pid_path(name, &pid, &sub) != 0)
            return -err_noent;
        struct proc_task_snap snap;
        proc__snap_task(pid, &snap);
        if (!snap.is_found_)
            return -err_noent;
        if (sub[0] == '\0')
        {
            struct vfs_node *dnode = (struct vfs_node *)malloc_kern(sizeof(struct vfs_node));
            if (!dnode)
                return -err_nomem;
            memset(dnode, 0, sizeof(*dnode));
            strncpy(dnode->name_, name, sizeof(dnode->name_) - 1);
            dnode->mode_ = 0040555U;
            dnode->uid_ = snap.uid_;
            dnode->gid_ = snap.gid_;
            dnode->refcount_ = 1;
            *out_node = dnode;
            return 0;
        }
        uid = snap.uid_;
        gid = snap.gid_;
        if (strcmp(sub, "status") == 0)
            content = proc__gen_pid_status(pid, &len);
        else if (strcmp(sub, "cmdline") == 0)
            content = proc__gen_pid_cmdline(pid, &len);
        else if (strcmp(sub, "stat") == 0)
            content = proc__gen_pid_stat(pid, &len);
        else if (strcmp(sub, "maps") == 0)
        {
            int err = -err_nomem;
            mode = 0100400;
            content = proc__gen_pid_maps(pid, &len, &err);
            open_err = err;
        }
        else if (strcmp(sub, "fd") == 0)
        {
            int err = -err_nomem;
            mode = 0100400;
            content = proc__gen_pid_fd(pid, &len, &err);
            open_err = err;
        }
        else
        {
            return -err_noent;
        }
    }
    if (!content)
        return (open_err < 0) ? open_err : -err_nomem;
    struct vfs_node *node = (struct vfs_node *)malloc_kern(sizeof(struct vfs_node));
    if (!node)
    {
        mfree_kern(content);
        return -err_nomem;
    }
    memset(node, 0, sizeof(struct vfs_node));
    struct proc_file_data *data = (struct proc_file_data *)malloc_kern(sizeof(struct proc_file_data));
    if (!data)
    {
        mfree_kern(content);
        mfree_kern(node);
        return -err_nomem;
    }
    data->buf_ = content;
    data->len_ = len;
    strncpy(node->name_, name, 255);
    node->size_ = len;
    node->mode_ = mode;
    node->uid_ = uid;
    node->gid_ = gid;
    node->read_ = proc__node_read;
    node->write_ = 0;
    node->close_ = proc__node_close;
    node->ptr_ = data;
    node->refcount_ = 1;
    *out_node = node;
    return 0;
}
static int proc__readdir(struct vfs_mount *mount, const char *path, struct vfs_dirent *entries, int max_entries)
{
    (void)mount;
    if (!entries || max_entries <= 0)
        return -err_inval;
    const char *name = path ? path : "";
    while (name[0] == '/')
        name++;
    if (name[0] != '\0')
    {
        if (strcmp(name, "meminfo") == 0 || strcmp(name, "cpuinfo") == 0 ||
            strcmp(name, "current") == 0 || strcmp(name, "tasks") == 0 ||
            strcmp(name, "version") == 0 || strcmp(name, "uptime") == 0 ||
            strcmp(name, "mounts") == 0 || strcmp(name, "console") == 0 || strcmp(name, "kmsg") == 0)
            return -err_notdir;
        int pid = -1;
        const char *sub = "";
        if (proc__parse_pid_path(name, &pid, &sub) != 0)
            return -err_noent;
        struct proc_task_snap snap;
        proc__snap_task(pid, &snap);
        if (!snap.is_found_)
            return -err_noent;
        if (sub[0] != '\0')
        {
            if (strcmp(sub, "status") == 0 || strcmp(sub, "cmdline") == 0 || strcmp(sub, "stat") == 0 || strcmp(sub, "maps") == 0 || strcmp(sub, "fd") == 0 || strcmp(sub, "exe") == 0)
                return -err_notdir;
            return -err_noent;
        }
        static const char *const pfiles[] = {"status", "cmdline", "stat", "maps", "fd", "exe"};
        int count = 0;
        for (int i = 0; i < 6 && count < max_entries; i++)
        {
            strncpy(entries[count].name_, pfiles[i], 63);
            entries[count].name_[63] = '\0';
            entries[count].size_ = 256;
            entries[count].is_dir_ = false;
            count++;
        }
        return count;
    }
    static const char *const root_files[] = {"meminfo", "cpuinfo", "current", "tasks", "version", "uptime", "mounts", "console", "kmsg"};
    int count = 0;
    for (int i = 0; i < 9 && count < max_entries; i++)
    {
        strncpy(entries[count].name_, root_files[i], 63);
        entries[count].name_[63] = '\0';
        entries[count].size_ = 512;
        entries[count].is_dir_ = false;
        count++;
    }
    if (count < max_entries)
    {
        strncpy(entries[count].name_, "self", 63);
        entries[count].name_[63] = '\0';
        entries[count].size_ = 0;
        entries[count].is_dir_ = true;
        count++;
    }
    extern struct task *task_queue__;
    irq_flags_t flags;
    spin_lock_irqsave(&global_task_lock__, &flags);
    if (task_queue__)
    {
        struct task *t = task_queue__;
        do
        {
            if (count >= max_entries)
                break;
            if (t->pid_ > 0)
            {
                char pbuf[32];
                proc__itoa((u64)t->pid_, pbuf, 10);
                strncpy(entries[count].name_, pbuf, 63);
                entries[count].name_[63] = '\0';
                entries[count].size_ = 0;
                entries[count].is_dir_ = true;
                count++;
            }
            t = t->global_next_;
        } while (t && t != task_queue__);
    }
    spin_unlock_irqrestore(&global_task_lock__, flags);
    return count;
}
static int proc__fill_exe_target(const struct proc_task_snap *snap, char *out_buf, int max_len)
{
    const char *src = snap->exe_path_;
    char fallback[256];
    if (!src[0] && snap->cmdline_[0])
    {
        int i = 0;
        while (snap->cmdline_[i] && snap->cmdline_[i] != ' ' && i < 255)
        {
            fallback[i] = snap->cmdline_[i];
            i++;
        }
        fallback[i] = '\0';
        src = fallback;
    }
    if (!src[0])
        return -err_noent;
    int len = (int)strlen(src);
    if (len > max_len)
        len = max_len;
    memcpy(out_buf, src, (usize)len);
    return len;
}
static int proc__readlink(struct vfs_mount *mount, const char *path, char *out_buf, int max_len)
{
    (void)mount;
    if (!path || !out_buf || max_len <= 0)
        return -err_inval;
    const char *name = path;
    while (name[0] == '/')
        name++;
    int pid = -1;
    const char *sub = "";
    if (proc__parse_pid_path(name, &pid, &sub) != 0)
        return -err_inval;
    if (strcmp(sub, "exe") != 0)
        return -err_inval;
    struct proc_task_snap snap;
    proc__snap_task(pid, &snap);
    if (!snap.is_found_)
        return -err_noent;
    if (cur_task && cur_task->is_ring3_ && cur_task->euid_ != 0 && (u32)cur_task->euid_ != snap.euid_)
        return -err_acces;
    return proc__fill_exe_target(&snap, out_buf, max_len);
}
static int proc__stat(struct vfs_mount *mount, const char *path, struct stat *out_st)
{
    (void)mount;
    if (!path || !out_st)
        return -err_inval;
    memset(out_st, 0, sizeof(struct stat));
    const char *name = path;
    while (name[0] == '/')
        name++;
    if (name[0] == '\0')
    {
        out_st->is_dir_ = 1;
        out_st->mode_ = 0040555;
        out_st->size_ = 0;
        return 0;
    }
    if (strcmp(name, "mounts") == 0)
    {
        u32 mlen = 0;
        char *mbuf = proc__gen_mounts(&mlen);
        if (mbuf)
            mfree_kern(mbuf);
        out_st->is_dir_ = 0;
        out_st->mode_ = 0100444;
        out_st->size_ = mlen;
        return 0;
    }
    if (strcmp(name, "kmsg") == 0)
    {
        out_st->is_dir_ = 0;
        out_st->mode_ = 0100400;
        out_st->size_ = klog__len();
        return 0;
    }
    if (strcmp(name, "meminfo") == 0 || strcmp(name, "cpuinfo") == 0 || strcmp(name, "current") == 0 || strcmp(name, "tasks") == 0 || strcmp(name, "version") == 0 || strcmp(name, "uptime") == 0 || strcmp(name, "console") == 0)
    {
        out_st->is_dir_ = 0;
        out_st->mode_ = 0100444;
        out_st->size_ = 512;
        return 0;
    }
    int pid = -1;
    const char *sub = "";
    if (proc__parse_pid_path(name, &pid, &sub) != 0)
        return -err_noent;
    struct proc_task_snap snap;
    proc__snap_task(pid, &snap);
    if (!snap.is_found_)
        return -err_noent;
    out_st->uid_ = snap.uid_;
    out_st->gid_ = snap.gid_;
    if (sub[0] == '\0')
    {
        out_st->is_dir_ = 1;
        out_st->mode_ = 0040555;
        out_st->size_ = 0;
        return 0;
    }
    if (strcmp(sub, "exe") == 0)
    {
        char tmp[256];
        int elen = proc__fill_exe_target(&snap, tmp, (int)sizeof(tmp));
        if (elen < 0)
            return -err_noent;
        out_st->is_dir_ = 0;
        out_st->mode_ = 0120777;
        out_st->size_ = (u32)elen;
        return 0;
    }
    if (strcmp(sub, "status") == 0 || strcmp(sub, "cmdline") == 0 || strcmp(sub, "stat") == 0)
    {
        out_st->is_dir_ = 0;
        out_st->mode_ = 0100444;
        out_st->size_ = 256;
        return 0;
    }
    if (strcmp(sub, "maps") == 0 || strcmp(sub, "fd") == 0)
    {
        out_st->is_dir_ = 0;
        out_st->mode_ = 0100400;
        out_st->size_ = 512;
        return 0;
    }
    return -err_noent;
}
struct vfs_fs_ops proc_fs_ops__ =
    {
        .name_ = "procfs",
        .mount_ = proc__mount,
        .open_node_ = proc__open_node,
        .readdir_ = proc__readdir,
        .mkdir_ = 0,
        .unlink_ = 0,
        .rename_ = 0,
        .stat_ = proc__stat,
        .lstat_ = proc__stat,
        .readlink_ = proc__readlink};

// end