// fat32.c
// last updated: 25/11/2026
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
struct fat32_file_handle
{
    struct fat32_fs_info *fs_;
    u32 p_cluster_;
};
// locked fat32_lock__ ->
static void fat32__inval_cache__(struct fat32_fs_info *fs)
{
    if (!fs)
        return;
    for (int i = 0; i < 16; i++)
        fs->path_cache_[i].path_[0] = '\0';
}
static u32 fat32__cluster_to_lba(const struct fat32_fs_info *fs, u32 cluster)
{
    if (!fs || cluster < 2)
        return 0;
    return fs->data_start_lba_ + ((cluster - 2) * fs->bpb_.sectors_per_cluster_);
}
// locked fat32_lock__ ->
static u32 fat32__fetch_next_cluster__(struct fat32_fs_info *fs, u32 cluster)
{
    u32 fat_sec = fs->fat_start_lba_ + ((cluster * 4U) / fs->bpb_.bytes_per_sector_);
    u32 fat_off = (cluster * 4U) % fs->bpb_.bytes_per_sector_;
    if (fs->cached_fat_sec_ != fat_sec)
    {
        if (blk__read_sects(fs->drive_, fat_sec, 1, fs->fat_sec_buf_, false) != 0)
            return 0x0FFFFFFFU;
        fs->cached_fat_sec_ = fat_sec;
    }
    u32 next_cluster = *((u32 *)(fs->fat_sec_buf_ + fat_off));
    return next_cluster & 0x0FFFFFFFU;
}
// locked fat32_lock__ ->
static u32 fat32__count_free_clusters__(struct fat32_fs_info *fs)
{
    if (!fs || fs->total_clusters_ == 0)
        return 0;
    u32 free_cnt = 0;
    u32 max_cl = fs->total_clusters_ + 2U;
    u32 max_fat_cl = (fs->bpb_.sectors_per_fat_32_ * fs->bpb_.bytes_per_sector_) / 4U;
    if (max_cl > max_fat_cl)
        max_cl = max_fat_cl;
    for (u32 cl = 2; cl < max_cl; cl++)
    {
        if (fat32__fetch_next_cluster__(fs, cl) == 0)
            free_cnt++;
    }
    return free_cnt;
}
// locked fat32_lock__ ->
static int fat32__init_fs__(struct fat32_fs_info *fs, int drive)
{
    if (!fs)
        return -err_inval;
    memset(fs, 0, sizeof(*fs));
    fs->drive_ = drive;
    fs->cached_fat_sec_ = 0xFFFFFFFFU;
    fs->cached_cl_ = 0xFFFFFFFFU;
    u8 boot_sector[512];
    if (blk__read_sects(drive, 0, 1, boot_sector, false) != 0)
        return -err_io;
    if (boot_sector[510] != 0x55 || boot_sector[511] != 0xAA)
        return -err_inval;
    memcpy(&fs->bpb_, boot_sector, sizeof(struct fat32_bpb));
    if (fs->bpb_.bytes_per_sector_ != 512U || fs->bpb_.sectors_per_cluster_ == 0 ||
        (fs->bpb_.sectors_per_cluster_ & (fs->bpb_.sectors_per_cluster_ - 1U)) != 0 ||
        fs->bpb_.num_fats_ == 0 || fs->bpb_.num_fats_ > 4U ||
        fs->bpb_.sectors_per_fat_16_ != 0 || fs->bpb_.root_dir_entries_ != 0 ||
        fs->bpb_.sectors_per_fat_32_ == 0 || fs->bpb_.total_sectors_32_ == 0 ||
        fs->bpb_.root_cluster_ < 2U)
        return -err_inval;
    fs->fat_start_lba_ = fs->bpb_.reserved_sectors_;
    if (fs->bpb_.total_sectors_32_ <= fs->fat_start_lba_ + (fs->bpb_.num_fats_ * fs->bpb_.sectors_per_fat_32_))
        return -err_inval;
    fs->data_start_lba_ = fs->fat_start_lba_ + (fs->bpb_.num_fats_ * fs->bpb_.sectors_per_fat_32_);
    fs->root_cluster_ = fs->bpb_.root_cluster_;
    fs->total_clusters_ = (fs->bpb_.total_sectors_32_ - fs->data_start_lba_) / fs->bpb_.sectors_per_cluster_;
    if (fs->total_clusters_ == 0)
        return -err_inval;
    fs->free_clusters_ = fat32__count_free_clusters__(fs);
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
// locked fat32_lock__ ->
static u32 fat32__grp_dir__(struct fat32_fs_info *fs, u32 dir_cluster, const char *target_name, u32 *out_size, u8 *out_attr)
{
    u8 *sector_buf = (u8 *)malloc_kern(fs->bpb_.bytes_per_sector_);
    if (!sector_buf)
        return 0;
    char current_lfn[65] = {0};
    u32 current_cluster = dir_cluster;
    u32 hops = 0;
    u32 max_hops = fs->total_clusters_ ? (fs->total_clusters_ + 2U) : 1048576U;
    while (current_cluster >= 2 && current_cluster < 0x0FFFFFF8U && hops++ < max_hops)
    {
        u32 lba = fat32__cluster_to_lba(fs, current_cluster);
        for (int s = 0; s < fs->bpb_.sectors_per_cluster_; s++)
        {
            blk__read_sects(fs->drive_, lba + (u32)s, 1, sector_buf, false);
            for (int i = 0; i < fs->bpb_.bytes_per_sector_; i += 32)
            {
                struct fat32_dir_entry *entry = (struct fat32_dir_entry *)(sector_buf + i);
                if (entry->name_[0] == 0x00)
                {
                    mfree_kern(sector_buf);
                    return 0;
                }
                if ((u8)entry->name_[0] == 0xE5)
                {
                    memset(current_lfn, 0, sizeof(current_lfn));
                    continue;
                }
                if (entry->attr_ == FAT_ATTR_LFN)
                {
                    struct fat32_lfn_entry *lfn = (struct fat32_lfn_entry *)entry;
                    if (lfn->order_ & 0x40)
                        memset(current_lfn, 0, sizeof(current_lfn));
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
                    memset(current_lfn, 0, sizeof(current_lfn));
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
                memset(current_lfn, 0, sizeof(current_lfn));
            }
        }
        current_cluster = fat32__fetch_next_cluster__(fs, current_cluster);
    }
    mfree_kern(sector_buf);
    return 0;
}
// locked fat32_lock__ ->
static u32 fat32__resolve_path__(struct fat32_fs_info *fs, const char *path, u32 *out_size, bool *out_is_dir)
{
    if (!fs || fs->drive_ < 0 || !path)
        return 0;
    if (path[0] == '/' && path[1] == '\0')
    {
        if (out_size)
            *out_size = 0;
        if (out_is_dir)
            *out_is_dir = true;
        return fs->root_cluster_;
    }
    for (int i = 0; i < 16; i++)
    {
        if (fs->path_cache_[i].path_[0] != '\0' && strcmp(fs->path_cache_[i].path_, path) == 0)
        {
            if (out_size)
                *out_size = fs->path_cache_[i].size_;
            if (out_is_dir)
                *out_is_dir = fs->path_cache_[i].is_dir_;
            return fs->path_cache_[i].cluster_;
        }
    }
    u32 current_cluster = fs->root_cluster_;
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
            current_cluster = fat32__grp_dir__(fs, current_cluster, token, &file_size, &file_attr);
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
        current_cluster = fat32__grp_dir__(fs, current_cluster, token, &file_size, &file_attr);
    if (current_cluster == 0)
        return 0;
    int empty_idx = -1;
    for (int i = 0; i < 16; i++)
    {
        if (fs->path_cache_[i].path_[0] == '\0')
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
        fs->path_cache_[empty_idx].path_[path_len] = path[path_len];
        path_len++;
    }
    fs->path_cache_[empty_idx].path_[path_len] = '\0';
    fs->path_cache_[empty_idx].cluster_ = current_cluster;
    fs->path_cache_[empty_idx].size_ = file_size;
    fs->path_cache_[empty_idx].is_dir_ = (file_attr & FAT_ATTR_DIRECTORY) != 0;
    if (out_size)
        *out_size = file_size;
    if (out_is_dir)
        *out_is_dir = (file_attr & FAT_ATTR_DIRECTORY) != 0;
    return current_cluster;
}
// locked fat32_lock__ ->
static int fat32__list_dir__(struct fat32_fs_info *fs, const char *path, struct fat32_dirent_info *out_entries, int max_entries)
{
    if (!fs || fs->drive_ < 0)
        return -err_nodev;
    u32 dir_cluster;
    if (path[0] == '/' && path[1] == '\0')
        dir_cluster = fs->root_cluster_;
    else
    {
        u32 dummy_size = 0;
        bool is_dir = false;
        dir_cluster = fat32__resolve_path__(fs, path, &dummy_size, &is_dir);
        if (dir_cluster == 0 || !is_dir)
            return -err_notdir;
    }
    if (max_entries <= 0 || !out_entries)
        return -err_inval;
    u32 sec_sz = fs->bpb_.bytes_per_sector_ ? fs->bpb_.bytes_per_sector_ : 512U;
    u8 *sector_buf = (u8 *)malloc_kern(sec_sz);
    if (!sector_buf)
        return -err_nomem;
    char current_lfn[256] = {0};
    int entry_count = 0;
    u32 current_cluster = dir_cluster;
    u32 hops = 0;
    u32 max_hops = fs->total_clusters_ ? (fs->total_clusters_ + 2U) : 1048576U;
    while (current_cluster >= 2 && current_cluster < 0x0FFFFFF8U && entry_count < max_entries && hops++ < max_hops)
    {
        u32 lba = fat32__cluster_to_lba(fs, current_cluster);
        for (int s = 0; s < fs->bpb_.sectors_per_cluster_; s++)
        {
            blk__read_sects(fs->drive_, lba + (u32)s, 1, sector_buf, false);
            for (int i = 0; i < fs->bpb_.bytes_per_sector_; i += 32)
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
        current_cluster = fat32__fetch_next_cluster__(fs, current_cluster);
    }
done:
    mfree_kern(sector_buf);
    return entry_count;
}
#include "fat32_write.inc"

// end