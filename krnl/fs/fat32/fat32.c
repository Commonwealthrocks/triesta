// fat32.c
// last updated: 26/12/2026
#include "fs/fat32.h"
#include "posix/errno.h"
#include "arch/smp.h"
#include "core/lock.h"
#include "core/task.h"
#include "dlib/string.h"
#include "drivers/bcache.h"
#include "drivers/blkdev.h"
#include "mm/heap.h"
#include "fs/path_handler.h"
#include "fs/vfs.h"
struct fat32_file_handle
{
    struct fat32_fs_info *fs_;
    u32 p_cluster_;
    u32 start_cluster_;
    char name_[256];
};
// locked fat32_lock__ ->
static void fat32__inval_cache__(struct fat32_fs_info *fs)
{
    if (!fs)
        return;
    for (int i = 0; i < 16; i++)
        fs->path_cache_[i].path_[0] = '\0';
}
static u64 fat32__cluster_to_lba(const struct fat32_fs_info *fs, u32 cluster)
{
    if (!fs || cluster < 2U || cluster >= fs->total_clusters_ + 2U)
        return 0;
    return (u64)fs->data_start_lba_ + ((u64)(cluster - 2U) * (u64)fs->bpb_.sectors_per_cluster_);
}
// locked fat32_lock__ ->
static u32 fat32__fetch_next_cluster__(struct fat32_fs_info *fs, u32 cluster)
{
    if (!fs || cluster < 2U || cluster >= fs->total_clusters_ + 2U)
        return 0x0FFFFFFFU;
    u64 fat_byte_off = (u64)cluster * 4ULL;
    u64 fat_sec_off = fat_byte_off / (u64)fs->bpb_.bytes_per_sector_;
    if (fat_sec_off >= (u64)fs->bpb_.sectors_per_fat_32_)
        return 0x0FFFFFFFU;
    u32 fat_sec = (u32)((u64)fs->fat_start_lba_ + fat_sec_off);
    u32 fat_off = (u32)(fat_byte_off % (u64)fs->bpb_.bytes_per_sector_);
    if (fs->cached_fat_sec_ != fat_sec)
    {
        if (bcache__read_sects(fs->drive_, fat_sec, 1, fs->fat_sec_buf_) != 0)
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
    u64 max_cl = (u64)fs->total_clusters_ + 2ULL;
    u64 max_fat_cl = ((u64)fs->bpb_.sectors_per_fat_32_ * (u64)fs->bpb_.bytes_per_sector_) / 4ULL;
    if (max_cl > max_fat_cl)
        max_cl = max_fat_cl;
    for (u64 cl = 2ULL; cl < max_cl; cl++)
    {
        if (fat32__fetch_next_cluster__(fs, (u32)cl) == 0)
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
    fs->next_free_hint_ = 2U;
    fs->cached_fat_sec_ = 0xFFFFFFFFU;
    fs->cached_cl_ = 0xFFFFFFFFU;
    u8 boot_sector[512];
    if (bcache__read_sects(drive, 0, 1, boot_sector) != 0)
        return -err_io;
    if (boot_sector[510] != 0x55 || boot_sector[511] != 0xAA)
        return -err_inval;
    memcpy(&fs->bpb_, boot_sector, sizeof(struct fat32_bpb));
    if (fs->bpb_.bytes_per_sector_ != 512U || fs->bpb_.sectors_per_cluster_ == 0 || (fs->bpb_.sectors_per_cluster_ & (fs->bpb_.sectors_per_cluster_ - 1U)) != 0 || fs->bpb_.reserved_sectors_ == 0 || fs->bpb_.num_fats_ == 0 || fs->bpb_.num_fats_ > 4U || fs->bpb_.sectors_per_fat_16_ != 0 || fs->bpb_.root_dir_entries_ != 0 || fs->bpb_.sectors_per_fat_32_ == 0 || fs->bpb_.total_sectors_32_ == 0 || fs->bpb_.root_cluster_ < 2U)
        return -err_inval;
    fs->fat_start_lba_ = fs->bpb_.reserved_sectors_;
    u64 fat_sectors = (u64)fs->bpb_.num_fats_ * (u64)fs->bpb_.sectors_per_fat_32_;
    if ((u64)fs->fat_start_lba_ + fat_sectors >= (u64)fs->bpb_.total_sectors_32_)
        return -err_inval;
    fs->data_start_lba_ = (u32)((u64)fs->fat_start_lba_ + fat_sectors);
    fs->root_cluster_ = fs->bpb_.root_cluster_;
    fs->total_clusters_ = (fs->bpb_.total_sectors_32_ - fs->data_start_lba_) / fs->bpb_.sectors_per_cluster_;
    if (fs->total_clusters_ == 0 || (u64)fs->root_cluster_ >= (u64)fs->total_clusters_ + 2ULL)
        return -err_inval;
    bool has_free_cnt = false;
    if (fs->bpb_.fs_info_sector_ > 0 && fs->bpb_.fs_info_sector_ < fs->bpb_.reserved_sectors_)
    {
        u8 fsi[512];
        if (bcache__read_sects(drive, fs->bpb_.fs_info_sector_, 1, fsi) == 0)
        {
            u32 lead = *(const u32 *)(fsi + 0);
            u32 struc = *(const u32 *)(fsi + 484);
            u32 trail = *(const u32 *)(fsi + 508);
            if (lead == 0x41615252U && struc == 0x61417272U && trail == 0xAA550000U)
            {
                fs->has_fsinfo_ = true;
                u32 fcnt = *(const u32 *)(fsi + 488);
                u32 nf = *(const u32 *)(fsi + 492);
                if (fcnt != 0xFFFFFFFFU && fcnt <= fs->total_clusters_)
                {
                    fs->free_clusters_ = fcnt;
                    has_free_cnt = true;
                }
                if (nf >= 2U && nf < fs->total_clusters_ + 2U)
                    fs->next_free_hint_ = nf;
            }
        }
    }
    if (!has_free_cnt)
        fs->free_clusters_ = fat32__count_free_clusters__(fs);
    return 0;
}
static bool is_fat32_name_match(const char *lfn, const char *target)
{
    int i = 0;
    while (lfn[i] != 0 && target[i] != 0 && i < 255)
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
static void fat32__decode_lfn_slot(const struct fat32_lfn_entry *lfn, char *out_buf, int buf_cap)
{
    if (!lfn || !out_buf || buf_cap < 2)
        return;
    int index = (lfn->order_ & 0x1F) - 1;
    if (index < 0 || index >= 20)
        return;
    int off = index * 13;
    int max_len = buf_cap - 1;
    for (int k = 0; k < 5 && off + k < max_len; k++)
    {
        u16 ch = lfn->name1_[k];
        out_buf[off + k] = (ch == 0xFFFF || ch == 0x0000) ? '\0' : (char)(ch & 0xFF);
    }
    for (int k = 0; k < 6 && off + 5 + k < max_len; k++)
    {
        u16 ch = lfn->name2_[k];
        out_buf[off + 5 + k] = (ch == 0xFFFF || ch == 0x0000) ? '\0' : (char)(ch & 0xFF);
    }
    for (int k = 0; k < 2 && off + 11 + k < max_len; k++)
    {
        u16 ch = lfn->name3_[k];
        out_buf[off + 11 + k] = (ch == 0xFFFF || ch == 0x0000) ? '\0' : (char)(ch & 0xFF);
    }
    out_buf[max_len] = '\0';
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
static bool is_fat32_grp_dir_ex__(struct fat32_fs_info *fs, u32 dir_cluster, const char *target_name, u32 *out_cluster, u32 *out_size, u8 *out_attr, u32 *out_ino, char *out_real_name, int out_name_cap)
{
    u8 *sector_buf = (u8 *)malloc_kern(fs->bpb_.bytes_per_sector_);
    if (!sector_buf)
        return false;
    char current_lfn[260] = {0};
    u32 current_cluster = dir_cluster;
    u32 hops = 0;
    u32 entry_seq = 0;
    u32 max_hops = fs->total_clusters_ ? (fs->total_clusters_ + 2U) : 1048576U;
    while (current_cluster >= 2 && current_cluster < 0x0FFFFFF8U && hops++ < max_hops)
    {
        u64 lba = fat32__cluster_to_lba(fs, current_cluster);
        if (lba == 0)
            break;
        for (int s = 0; s < fs->bpb_.sectors_per_cluster_; s++)
        {
            if (bcache__read_sects(fs->drive_, lba + (u64)s, 1, sector_buf) != 0)
            {
                mfree_kern(sector_buf);
                return false;
            }
            for (int i = 0; i < fs->bpb_.bytes_per_sector_; i += 32)
            {
                entry_seq++;
                struct fat32_dir_entry *entry = (struct fat32_dir_entry *)(sector_buf + i);
                if (entry->name_[0] == 0x00)
                {
                    mfree_kern(sector_buf);
                    return false;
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
                    fat32__decode_lfn_slot(lfn, current_lfn, 256);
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
                    u32 cl = ((u32)entry->cluster_high_ << 16) | entry->cluster_low_;
                    if (out_cluster)
                        *out_cluster = cl;
                    if (out_size)
                        *out_size = entry->file_size_;
                    if (out_attr)
                        *out_attr = entry->attr_;
                    if (out_ino)
                        *out_ino = (cl >= 2U) ? cl : (0x80000000U | ((dir_cluster & 0xFFFFU) << 12) | (entry_seq & 0xFFFU));
                    if (out_real_name && out_name_cap > 0)
                    {
                        strncpy(out_real_name, current_lfn, (usize)(out_name_cap - 1));
                        out_real_name[out_name_cap - 1] = '\0';
                    }
                    mfree_kern(sector_buf);
                    return true;
                }
                memset(current_lfn, 0, sizeof(current_lfn));
            }
        }
        current_cluster = fat32__fetch_next_cluster__(fs, current_cluster);
    }
    mfree_kern(sector_buf);
    return false;
}
// locked fat32_lock__ ->
static bool is_fat32_resolve_path_ex__(struct fat32_fs_info *fs, const char *path, u32 *out_cluster, u32 *out_size, bool *out_is_dir, u32 *out_ino)
{
    if (!fs || fs->drive_ < 0 || !path)
        return false;
    if (path[0] == '/' && path[1] == '\0')
    {
        if (out_cluster)
            *out_cluster = fs->root_cluster_;
        if (out_size)
            *out_size = 0;
        if (out_is_dir)
            *out_is_dir = true;
        if (out_ino)
            *out_ino = fs->root_cluster_;
        return true;
    }
    for (int i = 0; i < 16; i++)
    {
        if (fs->path_cache_[i].path_[0] != '\0' && strcmp(fs->path_cache_[i].path_, path) == 0)
        {
            if (out_cluster)
                *out_cluster = fs->path_cache_[i].cluster_;
            if (out_size)
                *out_size = fs->path_cache_[i].size_;
            if (out_is_dir)
                *out_is_dir = fs->path_cache_[i].is_dir_;
            if (out_ino)
                *out_ino = fs->path_cache_[i].ino_;
            return true;
        }
    }
    u32 current_cluster = fs->root_cluster_;
    u32 file_size = 0;
    u32 file_ino = fs->root_cluster_;
    u8 file_attr = FAT_ATTR_DIRECTORY;
    char token[256];
    int token_idx = 0;
    int path_idx = 0;
    if (path[path_idx] == '/')
        path_idx++;
    while (path[path_idx] != '\0')
    {
        if (path[path_idx] == '/')
        {
            token[token_idx] = '\0';
            if (!is_fat32_grp_dir_ex__(fs, current_cluster, token, &current_cluster, &file_size, &file_attr, &file_ino, 0, 0))
                return false;
            if (current_cluster == 0 || !(file_attr & FAT_ATTR_DIRECTORY))
                return false;
            token_idx = 0;
        }
        else if (token_idx < 255)
            token[token_idx++] = path[path_idx];
        else
            return false;
        path_idx++;
    }
    token[token_idx] = '\0';
    if (token_idx > 0)
    {
        if (!is_fat32_grp_dir_ex__(fs, current_cluster, token, &current_cluster, &file_size, &file_attr, &file_ino, 0, 0))
            return false;
    }
    usize path_len = strlen(path);
    if (path_len < sizeof(fs->path_cache_[0].path_))
    {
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
        memcpy(fs->path_cache_[empty_idx].path_, path, path_len + 1);
        fs->path_cache_[empty_idx].cluster_ = current_cluster;
        fs->path_cache_[empty_idx].ino_ = file_ino;
        fs->path_cache_[empty_idx].size_ = file_size;
        fs->path_cache_[empty_idx].is_dir_ = (file_attr & FAT_ATTR_DIRECTORY) != 0;
    }
    if (out_cluster)
        *out_cluster = current_cluster;
    if (out_size)
        *out_size = file_size;
    if (out_is_dir)
        *out_is_dir = (file_attr & FAT_ATTR_DIRECTORY) != 0;
    if (out_ino)
        *out_ino = file_ino;
    return true;
}
// locked fat32_lock__ ->
static int fat32__canon_path__(struct fat32_fs_info *fs, const char *path, char *out_buf, int out_cap)
{
    if (!fs || fs->drive_ < 0 || !path || !out_buf || out_cap < 2)
        return -err_inval;
    if (path[0] == '\0' || (path[0] == '/' && path[1] == '\0'))
    {
        out_buf[0] = '/';
        out_buf[1] = '\0';
        return 0;
    }
    u32 cur_cl = fs->root_cluster_;
    int out_len = 0;
    int p_idx = 0;
    while (path[p_idx] == '/')
        p_idx++;
    while (path[p_idx] != '\0')
    {
        char token[256];
        int tlen = 0;
        while (path[p_idx] != '\0' && path[p_idx] != '/' && tlen < 255)
            token[tlen++] = path[p_idx++];
        if (path[p_idx] != '\0' && path[p_idx] != '/')
            return -err_nametoolong;
        token[tlen] = '\0';
        while (path[p_idx] == '/')
            p_idx++;
        if (tlen == 0)
            continue;
        char real_name[256];
        u8 attr = 0;
        if (!is_fat32_grp_dir_ex__(fs, cur_cl, token, &cur_cl, 0, &attr, 0, real_name, (int)sizeof(real_name)))
            return -err_noent;
        int rlen = (int)strlen(real_name);
        if (out_len + 1 + rlen >= out_cap)
            return -err_nametoolong;
        out_buf[out_len++] = '/';
        memcpy(out_buf + out_len, real_name, (usize)rlen);
        out_len += rlen;
        if (path[p_idx] != '\0' && (cur_cl == 0 || (attr & FAT_ATTR_DIRECTORY) == 0))
            return -err_notdir;
    }
    if (out_len == 0)
        out_buf[out_len++] = '/';
    out_buf[out_len] = '\0';
    return 0;
}
// locked fat32_lock__ ->
static u32 fat32__resolve_path__(struct fat32_fs_info *fs, const char *path, u32 *out_size, bool *out_is_dir)
{
    u32 cl = 0;
    if (!is_fat32_resolve_path_ex__(fs, path, &cl, out_size, out_is_dir, 0))
        return 0;
    return cl;
}
// locked fat32_lock__ ->
static int fat32__list_dir_off__(struct fat32_fs_info *fs, const char *path, u64 offset, struct fat32_dirent_info *out_entries, int max_entries)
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
    u64 seen = 0;
    u32 current_cluster = dir_cluster;
    u32 hops = 0;
    u32 max_hops = fs->total_clusters_ ? (fs->total_clusters_ + 2U) : 1048576U;
    while (current_cluster >= 2 && current_cluster < 0x0FFFFFF8U && entry_count < max_entries && hops++ < max_hops)
    {
        u64 lba = fat32__cluster_to_lba(fs, current_cluster);
        if (lba == 0)
            break;
        for (int s = 0; s < fs->bpb_.sectors_per_cluster_; s++)
        {
            if (bcache__read_sects(fs->drive_, lba + (u64)s, 1, sector_buf) != 0)
                goto done;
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
                    if (lfn->order_ & 0x40)
                        memset(current_lfn, 0, sizeof(current_lfn));
                    fat32__decode_lfn_slot(lfn, current_lfn, (int)sizeof(current_lfn));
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
                if (seen < offset)
                {
                    seen++;
                    current_lfn[0] = '\0';
                    continue;
                }
                seen++;
                char short_name[13];
                fat32__parse_short_name(entry->name_, short_name, entry->nt_reserved_);
                const char *src_name = (current_lfn[0] != 0) ? current_lfn : short_name;
                int k = 0;
                while (src_name[k] && k < 255)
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