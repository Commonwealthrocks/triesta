// fat32.c
// last updated: 19/11/2026
#include "fat32.h"
#include "posix/errno.h"
#include "arch/smp.h"
#include "core/lock.h"
#include "dlib/string.h"
#include "drivers/blkdev.h"
#include "mm/heap.h"
#include "path_handler.h"
#include "vfs.h"
static smp_spinlock_t fat32_lock__ = SMP_SPINLOCK_INIT;
struct fat32_path_cache_ent
{
    char path_[128];
    u32 cluster_;
    u32 size_;
    bool is_dir_;
};
static struct fat32_path_cache_ent path_cache__[16];
static int cur_drive__ = -1;
static struct fat32_bpb bpb__;
static u32 fat_start_lba__;
static u32 data_start_lba__;
static u32 root_cluster__;
static u32 cached_fat_sec__ = 0xFFFFFFFFU;
static u8 fat_sec_buf__[512];
static struct fat32_dir_entry root_dir_cache__[256];
void fat32__inval_cache(void)
{
    for (int i = 0; i < 16; i++)
        path_cache__[i].path_[0] = '\0';
}
struct fat32_bpb *fat32__fetch_bpb(void)
{
    if (bpb__.bytes_per_sector_ == 0)
        return 0;
    return &bpb__;
}
static u32 fat32__cluster_to_lba(u32 cluster)
{
    if (cluster < 2)
        return 0;
    return data_start_lba__ + ((cluster - 2) * bpb__.sectors_per_cluster_);
}
static u32 fat32__fetch_next_cluster(u32 cluster)
{
    u32 fat_sec = fat_start_lba__ + ((cluster * 4) / bpb__.bytes_per_sector_);
    u32 fat_off = (cluster * 4) % bpb__.bytes_per_sector_;
    if (cached_fat_sec__ != fat_sec)
    {
        blk__read_sects(cur_drive__, fat_sec, 1, fat_sec_buf__, false);
        cached_fat_sec__ = fat_sec;
    }
    u32 next_cluster = *((u32 *)(fat_sec_buf__ + fat_off));
    return next_cluster & 0x0FFFFFFFU;
}
int fat32__init(int drive)
{
    cur_drive__ = drive;
    u8 boot_sector[512];
    if (blk__read_sects(cur_drive__, 0, 1, boot_sector, false) != 0)
        return -err_io;
    for (usize i = 0; i < sizeof(struct fat32_bpb); i++)
        ((u8 *)&bpb__)[i] = boot_sector[i];
    if (bpb__.bytes_per_sector_ != 512U || bpb__.sectors_per_cluster_ == 0 ||
        (bpb__.sectors_per_cluster_ & (bpb__.sectors_per_cluster_ - 1U)) != 0 ||
        bpb__.num_fats_ == 0 || bpb__.sectors_per_fat_32_ == 0)
        return -err_inval;
    cached_fat_sec__ = 0xFFFFFFFFU;
    fat32__inval_cache();
    fat_start_lba__ = bpb__.hidden_sectors_ + bpb__.reserved_sectors_;
    u32 root_dir_sects = ((bpb__.root_dir_entries_ * 32U) + (bpb__.bytes_per_sector_ - 1U)) / bpb__.bytes_per_sector_;
    data_start_lba__ = fat_start_lba__ + (bpb__.num_fats_ * bpb__.sectors_per_fat_32_) + root_dir_sects;
    root_cluster__ = bpb__.root_cluster_;
    return 0;
}
static bool is_fat32_name_match(const char *lfn, const char *target)
{
    int i = 0;
    while (lfn[i] != 0 && target[i] != 0 && i < 64)
    {
        char c1 = lfn[i];
        char c2 = target[i];
        if (c1 >= 'a' && c1 <= 'z')
            c1 -= 32;
        if (c2 >= 'a' && c2 <= 'z')
            c2 -= 32;
        if (c1 != c2)
            return false;
        i++;
    }
    return lfn[i] == target[i];
}
static void fat32__parse_short_name(const char *raw, char *out_name, u8 nt_reserved)
{
    int out_idx = 0;
    // nt_reserved == 0 usually comes from plain 8.3 tools; lowercase it
    bool lower_base = ((nt_reserved & 0x08) != 0) || (nt_reserved == 0);
    bool lower_ext = ((nt_reserved & 0x10) != 0) || (nt_reserved == 0);
    for (int i = 0; i < 8; i++)
    {
        if (raw[i] != ' ')
        {
            char c = raw[i];
            if (lower_base && c >= 'A' && c <= 'Z')
                c += 32;
            out_name[out_idx++] = c;
        }
    }
    if (raw[8] != ' ')
    {
        out_name[out_idx++] = '.';
        for (int i = 8; i < 11; i++)
        {
            if (raw[i] != ' ')
            {
                char c = raw[i];
                if (lower_ext && c >= 'A' && c <= 'Z')
                    c += 32;
                out_name[out_idx++] = c;
            }
        }
    }
    out_name[out_idx] = '\0';
}
static u32 fat32__grp_dir(u32 dir_cluster, const char *target_name, u32 *out_size, u8 *out_attr)
{
    u8 *sector_buf = (u8 *)malloc_kern(bpb__.bytes_per_sector_);
    if (!sector_buf)
        return 0;
    char current_lfn[65] = {0};
    u32 current_cluster = dir_cluster;
    while (current_cluster >= 2 && current_cluster < 0x0FFFFFF8U)
    {
        u32 lba = fat32__cluster_to_lba(current_cluster);
        for (int s = 0; s < bpb__.sectors_per_cluster_; s++)
        {
            blk__read_sects(cur_drive__, lba + (u32)s, 1, sector_buf, false);
            for (int i = 0; i < bpb__.bytes_per_sector_; i += 32)
            {
                struct fat32_dir_entry *entry = (struct fat32_dir_entry *)(sector_buf + i);
                if (entry->name_[0] == 0x00)
                {
                    mfree_kern(sector_buf);
                    return 0;
                }
                if ((u8)entry->name_[0] == 0xE5)
                {
                    for (int k = 0; k < 65; k++)
                        current_lfn[k] = 0;
                    continue;
                }
                if (entry->attr_ == FAT_ATTR_LFN)
                {
                    struct fat32_lfn_entry *lfn = (struct fat32_lfn_entry *)entry;
                    if (lfn->order_ & 0x40)
                    {
                        for (int k = 0; k < 65; k++)
                            current_lfn[k] = 0;
                    }
                    int index = (lfn->order_ & 0x1F) - 1;
                    if (index >= 0 && index < 5)
                    {
                        int off = index * 13;
                        for (int k = 0; k < 5 && off + k < 64; k++)
                        {
                            u16 ch = lfn->name1_[k];
                            current_lfn[off + k] = (ch == 0xFFFF || ch == 0x0000) ? '\0' : (char)(ch & 0xFF);
                        }
                        for (int k = 0; k < 6 && off + 5 + k < 64; k++)
                        {
                            u16 ch = lfn->name2_[k];
                            current_lfn[off + 5 + k] = (ch == 0xFFFF || ch == 0x0000) ? '\0' : (char)(ch & 0xFF);
                        }
                        for (int k = 0; k < 2 && off + 11 + k < 64; k++)
                        {
                            u16 ch = lfn->name3_[k];
                            current_lfn[off + 11 + k] = (ch == 0xFFFF || ch == 0x0000) ? '\0' : (char)(ch & 0xFF);
                        }
                    }
                    continue;
                }
                if (entry->attr_ & FAT_ATTR_VOLUME_ID)
                {
                    for (int k = 0; k < 65; k++)
                        current_lfn[k] = 0;
                    continue;
                }
                if (current_lfn[0] == '\0')
                {
                    char short_name[13];
                    fat32__parse_short_name(entry->name_, short_name, entry->nt_reserved_);
                    for (int k = 0; k < 13; k++)
                        current_lfn[k] = short_name[k];
                }
                if (is_fat32_name_match(current_lfn, target_name))
                {
                    if (out_size)
                        *out_size = entry->file_size_;
                    if (out_attr)
                        *out_attr = entry->attr_;
                    u32 ret = ((u32)entry->cluster_high_ << 16) | entry->cluster_low_;
                    mfree_kern(sector_buf);
                    return ret;
                }
                for (int k = 0; k < 65; k++)
                    current_lfn[k] = 0;
            }
        }
        current_cluster = fat32__fetch_next_cluster(current_cluster);
    }
    mfree_kern(sector_buf);
    return 0;
}
int fat32__read_file(const char *path, u8 *out_buf)
{
    if (cur_drive__ == -1)
        return -err_nodev;
    char safe_path[256];
    path__norm(path, safe_path, (int)sizeof(safe_path));
    u32 current_cluster = root_cluster__;
    u32 file_size = 0;
    char token[65];
    int token_idx = 0;
    int path_idx = 0;
    if (safe_path[path_idx] == '/')
        path_idx++;
    while (safe_path[path_idx] != '\0')
    {
        if (safe_path[path_idx] == '/')
        {
            token[token_idx] = '\0';
            current_cluster = fat32__grp_dir(current_cluster, token, &file_size, 0);
            if (current_cluster == 0)
                return -err_noent;
            token_idx = 0;
        }
        else if (token_idx < 64)
            token[token_idx++] = safe_path[path_idx];
        path_idx++;
    }
    token[token_idx] = '\0';
    if (token_idx > 0)
        current_cluster = fat32__grp_dir(current_cluster, token, &file_size, 0);
    if (current_cluster == 0)
        return -err_noent;
    if (file_size == 0)
        return 0;
    u32 cluster_size = (u32)bpb__.sectors_per_cluster_ * bpb__.bytes_per_sector_;
    u8 *cluster_buf = cluster_size ? (u8 *)malloc_kern(cluster_size) : 0;
    if (!cluster_buf)
        return -err_nomem;
    u32 bytes_read = 0;
    while (current_cluster < 0x0FFFFFF8U && bytes_read < file_size)
    {
        u32 lba = fat32__cluster_to_lba(current_cluster);
        blk__read_sects(cur_drive__, lba, bpb__.sectors_per_cluster_, cluster_buf, false);
        u32 rem = file_size - bytes_read;
        u32 to_copy = (rem < cluster_size) ? rem : cluster_size;
        memcpy(out_buf + bytes_read, cluster_buf, to_copy);
        bytes_read += to_copy;
        current_cluster = fat32__fetch_next_cluster(current_cluster);
    }
    mfree_kern(cluster_buf);
    return (int)bytes_read;
}
int fat32__list_root(struct fat32_dir_entry **out_entries)
{
    if (cur_drive__ == -1)
        return -err_nodev;
    u32 cluster_size = (u32)bpb__.sectors_per_cluster_ * bpb__.bytes_per_sector_;
    u8 *cluster_buf = cluster_size ? (u8 *)malloc_kern(cluster_size) : 0;
    if (!cluster_buf)
        return -err_nomem;
    u32 current_cluster = root_cluster__;
    int entry_count = 0;
    while (current_cluster < 0x0FFFFFF8U)
    {
        u32 lba = fat32__cluster_to_lba(current_cluster);
        blk__read_sects(cur_drive__, lba, bpb__.sectors_per_cluster_, cluster_buf, false);
        for (int i = 0; i < bpb__.sectors_per_cluster_ * bpb__.bytes_per_sector_; i += 32)
        {
            struct fat32_dir_entry *entry = (struct fat32_dir_entry *)(cluster_buf + i);
            if (entry->name_[0] == 0x00)
            {
                *out_entries = root_dir_cache__;
                mfree_kern(cluster_buf);
                return entry_count;
            }
            if ((u8)entry->name_[0] == 0xE5)
                continue;
            if (entry_count < 256)
                root_dir_cache__[entry_count++] = *entry;
        }
        current_cluster = fat32__fetch_next_cluster(current_cluster);
    }
    *out_entries = root_dir_cache__;
    mfree_kern(cluster_buf);
    return entry_count;
}
u32 fat32__resolve_path(const char *path, u32 *out_size, bool *out_is_dir)
{
    if (cur_drive__ == -1)
        return 0;
    if (path[0] == '/' && path[1] == '\0')
    {
        if (out_size)
            *out_size = 0;
        if (out_is_dir)
            *out_is_dir = true;
        return root_cluster__;
    }
    for (int i = 0; i < 16; i++)
    {
        if (path_cache__[i].path_[0] != '\0' && strcmp(path_cache__[i].path_, path) == 0)
        {
            if (out_size)
                *out_size = path_cache__[i].size_;
            if (out_is_dir)
                *out_is_dir = path_cache__[i].is_dir_;
            return path_cache__[i].cluster_;
        }
    }
    u32 current_cluster = root_cluster__;
    u32 file_size = 0;
    u8 file_attr = FAT_ATTR_DIRECTORY;
    char token[65];
    int token_idx = 0;
    int path_idx = 0;
    if (path[path_idx] == '/')
        path_idx++;
    while (path[path_idx] != '\0')
    {
        if (path[path_idx] == '/')
        {
            token[token_idx] = '\0';
            current_cluster = fat32__grp_dir(current_cluster, token, &file_size, &file_attr);
            if (current_cluster == 0)
                return 0;
            token_idx = 0;
        }
        else if (token_idx < 64)
            token[token_idx++] = path[path_idx];
        path_idx++;
    }
    token[token_idx] = '\0';
    if (token_idx > 0)
        current_cluster = fat32__grp_dir(current_cluster, token, &file_size, &file_attr);
    if (current_cluster == 0)
        return 0;
    int empty_idx = -1;
    for (int i = 0; i < 16; i++)
    {
        if (path_cache__[i].path_[0] == '\0')
        {
            empty_idx = i;
            break;
        }
    }
    if (empty_idx == -1)
        empty_idx = 0;
    int path_len = 0;
    while (path[path_len] && path_len < 127)
    {
        path_cache__[empty_idx].path_[path_len] = path[path_len];
        path_len++;
    }
    path_cache__[empty_idx].path_[path_len] = '\0';
    path_cache__[empty_idx].cluster_ = current_cluster;
    path_cache__[empty_idx].size_ = file_size;
    path_cache__[empty_idx].is_dir_ = (file_attr & FAT_ATTR_DIRECTORY) != 0;
    if (out_size)
        *out_size = file_size;
    if (out_is_dir)
        *out_is_dir = (file_attr & FAT_ATTR_DIRECTORY) != 0;
    return current_cluster;
}
int fat32__list_dir(const char *path, struct fat32_dirent_info *out_entries, int max_entries)
{
    if (cur_drive__ == -1)
        return -err_nodev;
    u32 dir_cluster;
    if (path[0] == '/' && path[1] == '\0')
        dir_cluster = root_cluster__;
    else
    {
        u32 dummy_size = 0;
        bool is_dir = false;
        dir_cluster = fat32__resolve_path(path, &dummy_size, &is_dir);
        if (dir_cluster == 0 || !is_dir)
            return -err_notdir;
    }
    if (max_entries <= 0 || !out_entries)
        return -err_inval;
    u32 sec_sz = bpb__.bytes_per_sector_ ? bpb__.bytes_per_sector_ : 512U;
    u8 *sector_buf = (u8 *)malloc_kern(sec_sz);
    if (!sector_buf)
        return -err_nomem;
    char current_lfn[256] = {0};
    int entry_count = 0;
    u32 current_cluster = dir_cluster;
    while (current_cluster < 0x0FFFFFF8U && entry_count < max_entries)
    {
        u32 lba = fat32__cluster_to_lba(current_cluster);
        for (int s = 0; s < bpb__.sectors_per_cluster_; s++)
        {
            blk__read_sects(cur_drive__, lba + (u32)s, 1, sector_buf, false);
            for (int i = 0; i < bpb__.bytes_per_sector_; i += 32)
            {
                struct fat32_dir_entry *entry = (struct fat32_dir_entry *)(sector_buf + i);
                if (entry->name_[0] == 0x00)
                    goto done;
                if ((u8)entry->name_[0] == 0xE5)
                {
                    current_lfn[0] = '\0';
                    continue;
                }
                if (entry->attr_ == FAT_ATTR_LFN)
                {
                    struct fat32_lfn_entry *lfn = (struct fat32_lfn_entry *)entry;
                    int order = lfn->order_ & 0x1F;
                    int idx = (order - 1) * 13;
                    if (order > 0 && idx >= 0 && (idx + 13) < (int)sizeof(current_lfn))
                    {
                        for (int j = 0; j < 5; j++)
                            current_lfn[idx + j] = (char)(lfn->name1_[j] & 0xFF);
                        for (int j = 0; j < 6; j++)
                            current_lfn[idx + 5 + j] = (char)(lfn->name2_[j] & 0xFF);
                        for (int j = 0; j < 2; j++)
                            current_lfn[idx + 11 + j] = (char)(lfn->name3_[j] & 0xFF);
                        current_lfn[sizeof(current_lfn) - 1] = '\0';
                    }
                    continue;
                }
                if (entry->attr_ & FAT_ATTR_VOLUME_ID)
                {
                    current_lfn[0] = '\0';
                    continue;
                }
                if (entry->name_[0] == '.' && (entry->name_[1] == ' ' || entry->name_[1] == '.'))
                {
                    current_lfn[0] = '\0';
                    continue;
                }
                char short_name[13];
                fat32__parse_short_name(entry->name_, short_name, entry->nt_reserved_);
                const char *src_name = (current_lfn[0] != 0) ? current_lfn : short_name;
                int k = 0;
                while (src_name[k] && k < 63)
                {
                    out_entries[entry_count].name_[k] = src_name[k];
                    k++;
                }
                out_entries[entry_count].name_[k] = '\0';
                out_entries[entry_count].size_ = entry->file_size_;
                out_entries[entry_count].is_dir_ = (entry->attr_ & FAT_ATTR_DIRECTORY) != 0;
                entry_count++;
                current_lfn[0] = '\0';
                if (entry_count >= max_entries)
                    goto done;
            }
        }
        current_cluster = fat32__fetch_next_cluster(current_cluster);
    }
done:
    mfree_kern(sector_buf);
    return entry_count;
}
#include "fat32_write.inc"

// end