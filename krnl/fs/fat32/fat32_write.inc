// fat32_write.inc
// last updated: 23/12/2026
static bool is_fat32_write_allowed(const struct fat32_fs_info *fs)
{
    if (!cur_task || !cur_task->is_ring3_ || cur_task->euid_ == 0)
        return true;
    return fs && (u32)cur_task->euid_ == fs->mount_uid_;
}
// locked fat32_lock__ ->
static int fat32__write_fat_all__(struct fat32_fs_info *fs, u32 fat_sec_off, const u8 *fat_buf)
{
    int rc = 0;
    u32 nfats = fs->bpb_.num_fats_ ? fs->bpb_.num_fats_ : 1U;
    for (u32 f = 0; f < nfats; f++)
    {
        u32 lba = fs->fat_start_lba_ + (f * fs->bpb_.sectors_per_fat_32_) + fat_sec_off;
        int wr = bcache__write_sects(fs->drive_, lba, 1, fat_buf);
        if (wr != 0 && rc == 0)
            rc = wr;
    }
    return rc;
}
// locked fat32_lock__ ->
static u32 fat32__alloc_cluster__(struct fat32_fs_info *fs)
{
    u8 *fat_buf = (u8 *)malloc_kern(fs->bpb_.bytes_per_sector_);
    if (!fat_buf)
        return 0;
    u64 max_cl64 = (u64)fs->total_clusters_ + 2ULL;
    u64 max_fat_cl64 = ((u64)fs->bpb_.sectors_per_fat_32_ * (u64)fs->bpb_.bytes_per_sector_) / 4ULL;
    if (max_cl64 > max_fat_cl64)
        max_cl64 = max_fat_cl64;
    if (max_cl64 > 0x0FFFFFF8ULL)
        max_cl64 = 0x0FFFFFF8ULL;
    u32 max_cl = (u32)max_cl64;
    if (max_cl <= 2U)
    {
        mfree_kern(fat_buf);
        return 0;
    }
    u32 cluster_size = (u32)fs->bpb_.sectors_per_cluster_ * fs->bpb_.bytes_per_sector_;
    u32 start_cl = (fs->next_free_hint_ >= 2U && fs->next_free_hint_ < max_cl) ? fs->next_free_hint_ : 2U;
    u32 total_scan = max_cl - 2U;
    u32 loaded_sec = 0xFFFFFFFFU;
    for (u32 step = 0; step < total_scan; step++)
    {
        u32 i = start_cl + step;
        if (i >= max_cl)
            i = 2U + (i - max_cl);
        u32 fat_off = i * 4U;
        u32 fat_sec_off = fat_off / fs->bpb_.bytes_per_sector_;
        u32 fat_sec = fs->fat_start_lba_ + fat_sec_off;
        u32 ent_off = fat_off % fs->bpb_.bytes_per_sector_;
        if (loaded_sec != fat_sec)
        {
            if (bcache__read_sects(fs->drive_, fat_sec, 1, fat_buf) != 0)
            {
                mfree_kern(fat_buf);
                return 0;
            }
            loaded_sec = fat_sec;
        }
        u32 val = (*(u32 *)(fat_buf + ent_off)) & 0x0FFFFFFFU;
        if (val == 0)
        {
            u32 new_val = 0x0FFFFFFFU;
            *(u32 *)(fat_buf + ent_off) = (*(u32 *)(fat_buf + ent_off) & 0xF0000000U) | new_val;
            if (fat32__write_fat_all__(fs, fat_sec_off, fat_buf) != 0)
            {
                mfree_kern(fat_buf);
                return 0;
            }
            if (fs->cached_fat_sec_ == fat_sec)
                fs->cached_fat_sec_ = 0xFFFFFFFFU;
            if (fs->free_clusters_ > 0)
                fs->free_clusters_--;
            fs->next_free_hint_ = (i + 1U < max_cl) ? (i + 1U) : 2U;
            u8 *zero_buf = (u8 *)malloc_kern(cluster_size);
            if (zero_buf)
            {
                u64 zlba = fat32__cluster_to_lba(fs, i);
                memset(zero_buf, 0, cluster_size);
                if (zlba != 0)
                    bcache__write_sects(fs->drive_, zlba, fs->bpb_.sectors_per_cluster_, zero_buf);
                mfree_kern(zero_buf);
            }
            mfree_kern(fat_buf);
            return i;
        }
    }
    mfree_kern(fat_buf);
    return 0;
}
// locked fat32_lock__ ->
static void fat32__set_next_cluster__(struct fat32_fs_info *fs, u32 cluster, u32 next_cluster)
{
    if (!fs || cluster < 2U || cluster >= fs->total_clusters_ + 2U)
        return;
    u64 fat_byte_off = (u64)cluster * 4ULL;
    u64 fat_sec_off = fat_byte_off / (u64)fs->bpb_.bytes_per_sector_;
    if (fat_sec_off >= (u64)fs->bpb_.sectors_per_fat_32_)
        return;
    u8 *fat_buf = (u8 *)malloc_kern(fs->bpb_.bytes_per_sector_);
    if (!fat_buf)
        return;
    u32 fat_sec = (u32)((u64)fs->fat_start_lba_ + fat_sec_off);
    u32 ent_off = (u32)(fat_byte_off % (u64)fs->bpb_.bytes_per_sector_);
    if (bcache__read_sects(fs->drive_, fat_sec, 1, fat_buf) != 0)
    {
        mfree_kern(fat_buf);
        return;
    }
    u32 prev = (*(u32 *)(fat_buf + ent_off)) & 0x0FFFFFFFU;
    u32 nxt = next_cluster & 0x0FFFFFFFU;
    *(u32 *)(fat_buf + ent_off) = (*(u32 *)(fat_buf + ent_off) & 0xF0000000U) | nxt;
    fat32__write_fat_all__(fs, (u32)fat_sec_off, fat_buf);
    if (fs->cached_fat_sec_ == fat_sec)
        fs->cached_fat_sec_ = 0xFFFFFFFFU;
    if (prev != 0 && nxt == 0)
    {
        if (fs->free_clusters_ < fs->total_clusters_)
            fs->free_clusters_++;
        if (cluster >= 2U && (fs->next_free_hint_ < 2U || cluster < fs->next_free_hint_))
            fs->next_free_hint_ = cluster;
    }
    else if (prev == 0 && nxt != 0 && fs->free_clusters_ > 0)
    {
        fs->free_clusters_--;
    }
    mfree_kern(fat_buf);
}
// locked fat32_lock__ ->
static bool is_fat32_sfn_used__(struct fat32_fs_info *fs, u32 dir_cluster, const u8 sfn[11])
{
    u8 *sec = (u8 *)malloc_kern(fs->bpb_.bytes_per_sector_);
    if (!sec)
        return false;
    u32 cur = dir_cluster;
    u32 hops = 0;
    u32 max_hops = fs->total_clusters_ ? (fs->total_clusters_ + 2U) : 1048576U;
    while (cur >= 2 && cur < 0x0FFFFFF8U && hops++ < max_hops)
    {
        u64 lba = fat32__cluster_to_lba(fs, cur);
        if (lba == 0)
            break;
        for (int s = 0; s < fs->bpb_.sectors_per_cluster_; s++)
        {
            if (bcache__read_sects(fs->drive_, lba + (u64)s, 1, sec) != 0)
            {
                mfree_kern(sec);
                return false;
            }
            for (int i = 0; i < fs->bpb_.bytes_per_sector_; i += 32)
            {
                const struct fat32_dir_entry *ent = (const struct fat32_dir_entry *)(sec + i);
                if (ent->name_[0] == 0x00)
                {
                    mfree_kern(sec);
                    return false;
                }
                if ((u8)ent->name_[0] == 0xE5 || ent->attr_ == FAT_ATTR_LFN)
                    continue;
                if (memcmp(ent->name_, sfn, 11) == 0)
                {
                    mfree_kern(sec);
                    return true;
                }
            }
        }
        cur = fat32__fetch_next_cluster__(fs, cur);
    }
    mfree_kern(sec);
    return false;
}
static u8 fat32__lfn_checksum(const u8 *short_name)
{
    u8 sum = 0;
    for (int i = 0; i < 11; i++)
        sum = (u8)((((sum & 1) << 7) | ((sum & 0xFE) >> 1)) + short_name[i]);
    return sum;
}
// locked fat32_lock__ ->
static u32 fat32__create_entry_ext__(struct fat32_fs_info *fs, u32 parent_cluster, const char *name, bool is_dir, u32 existing_cluster, u32 existing_size, u8 existing_attr, bool init_dir_dots)
{
    u32 cluster;
    if (existing_cluster == 0)
    {
        cluster = fat32__alloc_cluster__(fs);
        if (cluster == 0)
            return 0;
    }
    else
    {
        cluster = existing_cluster;
    }
    u8 short_name[11] = {' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' '};
    int dot_idx = -1;
    int name_len = (int)strlen(name);
    for (int i = name_len - 1; i >= 0; i--)
    {
        if (name[i] == '.')
        {
            dot_idx = i;
            break;
        }
    }
    int base_len = (dot_idx != -1) ? dot_idx : name_len;
    int s_pos = 0;
    for (int i = 0; i < base_len && s_pos < 6; i++)
    {
        char c = name[i];
        if (c == ' ' || c == '.')
            continue;
        if (c >= 'a' && c <= 'z')
            c -= 32;
        short_name[s_pos++] = (u8)c;
    }
    if (s_pos == 0)
        short_name[s_pos++] = '_';
    if (dot_idx != -1)
    {
        int e_pos = 8;
        for (int i = dot_idx + 1; i < name_len && e_pos < 11; i++)
        {
            char c = name[i];
            if (c == ' ')
                continue;
            if (c >= 'a' && c <= 'z')
                c -= 32;
            short_name[e_pos++] = (u8)c;
        }
    }
    int base_keep = s_pos;
    for (int seq = 1; seq <= 99; seq++)
    {
        int k = base_keep;
        if (seq >= 10 && k > 5)
            k = 5;
        for (int z = k; z < 8; z++)
            short_name[z] = ' ';
        short_name[k++] = '~';
        if (seq >= 10)
            short_name[k++] = (u8)('0' + (seq / 10));
        short_name[k++] = (u8)('0' + (seq % 10));
        if (!is_fat32_sfn_used__(fs, parent_cluster, short_name))
            break;
    }
    struct fat32_dir_entry sfn_entry;
    memset(&sfn_entry, 0, sizeof(sfn_entry));
    for (int i = 0; i < 11; i++)
        sfn_entry.name_[i] = (char)short_name[i];
    sfn_entry.attr_ = (existing_cluster != 0) ? existing_attr : (is_dir ? FAT_ATTR_DIRECTORY : FAT_ATTR_ARCHIVE);
    sfn_entry.cluster_high_ = (u16)((cluster >> 16) & 0xFFFFU);
    sfn_entry.cluster_low_ = (u16)(cluster & 0xFFFFU);
    sfn_entry.file_size_ = (existing_cluster != 0) ? existing_size : 0;
    u8 chksum = fat32__lfn_checksum(short_name);
    int lfn_entries = (name_len + 12) / 13;
    if (lfn_entries < 1)
        lfn_entries = 1;
    if (lfn_entries > 20)
        lfn_entries = 20;
    int needed_entries = lfn_entries + 1;
    struct fat32_lfn_entry lfn_array[20];
    for (int e = 0; e < lfn_entries; e++)
    {
        memset(&lfn_array[e], 0, sizeof(struct fat32_lfn_entry));
        lfn_array[e].order_ = (u8)((e + 1) | (e == lfn_entries - 1 ? 0x40 : 0x00));
        lfn_array[e].attr_ = FAT_ATTR_LFN;
        lfn_array[e].type_ = 0;
        lfn_array[e].checksum_ = chksum;
        int off = e * 13;
        for (int i = 0; i < 5; i++)
            lfn_array[e].name1_[i] = (off + i < name_len) ? (u8)name[off + i] : (u16)(off + i == name_len ? '\0' : 0xFFFF);
        for (int i = 0; i < 6; i++)
            lfn_array[e].name2_[i] = (off + i + 5 < name_len) ? (u8)name[off + i + 5] : (u16)(off + i + 5 == name_len ? '\0' : 0xFFFF);
        for (int i = 0; i < 2; i++)
            lfn_array[e].name3_[i] = (off + i + 11 < name_len) ? (u8)name[off + i + 11] : (u16)(off + i + 11 == name_len ? '\0' : 0xFFFF);
    }
    u32 cluster_size = (u32)fs->bpb_.sectors_per_cluster_ * fs->bpb_.bytes_per_sector_;
    if (needed_entries * 32 > (int)cluster_size)
    {
        if (existing_cluster == 0)
            fat32__set_next_cluster__(fs, cluster, 0);
        return 0;
    }
    u8 *cluster_buf = (u8 *)malloc_kern(cluster_size);
    if (!cluster_buf)
    {
        if (existing_cluster == 0)
            fat32__set_next_cluster__(fs, cluster, 0);
        return 0;
    }
    u32 current_cluster = parent_cluster;
    u32 prev_cluster = 0;
    u32 hops = 0;
    u32 max_hops = fs->total_clusters_ ? (fs->total_clusters_ + 2U) : 1048576U;
    while (hops++ < max_hops)
    {
        if (current_cluster >= 0x0FFFFFF8U || current_cluster < 2)
        {
            if (prev_cluster == 0)
                break;
            u32 ext_cluster = fat32__alloc_cluster__(fs);
            if (!ext_cluster)
                break;
            fat32__set_next_cluster__(fs, prev_cluster, ext_cluster);
            current_cluster = ext_cluster;
        }
        u64 lba = fat32__cluster_to_lba(fs, current_cluster);
        if (lba == 0)
            break;
        if (bcache__read_sects(fs->drive_, lba, fs->bpb_.sectors_per_cluster_, cluster_buf) != 0)
            break;
        for (int i = 0; i <= (int)cluster_size - (needed_entries * 32); i += 32)
        {
            bool found_free = true;
            for (int j = 0; j < needed_entries; j++)
            {
                struct fat32_dir_entry *check = (struct fat32_dir_entry *)(cluster_buf + i + (j * 32));
                if (check->name_[0] != 0x00 && (u8)check->name_[0] != 0xE5)
                {
                    found_free = false;
                    break;
                }
            }
            if (found_free)
            {
                for (int j = 0; j < lfn_entries; j++)
                    memcpy(cluster_buf + i + (j * 32), &lfn_array[lfn_entries - 1 - j], 32);
                memcpy(cluster_buf + i + (lfn_entries * 32), &sfn_entry, 32);
                bcache__write_sects(fs->drive_, lba, fs->bpb_.sectors_per_cluster_, cluster_buf);
                if (init_dir_dots)
                {
                    memset(cluster_buf, 0, cluster_size);
                    struct fat32_dir_entry dot;
                    memset(&dot, 0, sizeof(dot));
                    dot.name_[0] = '.';
                    for (int k = 1; k < 11; k++)
                        dot.name_[k] = ' ';
                    dot.attr_ = FAT_ATTR_DIRECTORY;
                    dot.cluster_high_ = (u16)((cluster >> 16) & 0xFFFFU);
                    dot.cluster_low_ = (u16)(cluster & 0xFFFFU);
                    memcpy(cluster_buf, &dot, 32);
                    struct fat32_dir_entry dotdot;
                    memset(&dotdot, 0, sizeof(dotdot));
                    dotdot.name_[0] = '.';
                    dotdot.name_[1] = '.';
                    for (int k = 2; k < 11; k++)
                        dotdot.name_[k] = ' ';
                    dotdot.attr_ = FAT_ATTR_DIRECTORY;
                    u32 p_cluster = (parent_cluster == fs->root_cluster_) ? 0 : parent_cluster;
                    dotdot.cluster_high_ = (u16)((p_cluster >> 16) & 0xFFFFU);
                    dotdot.cluster_low_ = (u16)(p_cluster & 0xFFFFU);
                    memcpy(cluster_buf + 32, &dotdot, 32);
                    u64 new_lba = fat32__cluster_to_lba(fs, cluster);
                    if (new_lba != 0)
                        bcache__write_sects(fs->drive_, new_lba, fs->bpb_.sectors_per_cluster_, cluster_buf);
                }
                mfree_kern(cluster_buf);
                return cluster;
            }
        }
        prev_cluster = current_cluster;
        current_cluster = fat32__fetch_next_cluster__(fs, current_cluster);
    }
    mfree_kern(cluster_buf);
    if (existing_cluster == 0)
        fat32__set_next_cluster__(fs, cluster, 0);
    return 0;
}
// locked fat32_lock__ ->
static u32 fat32__create_entry__(struct fat32_fs_info *fs, u32 parent_cluster, const char *name, bool is_dir)
{
    return fat32__create_entry_ext__(fs, parent_cluster, name, is_dir, 0, 0, 0, is_dir);
}
static int fat32__unlink__(struct fat32_fs_info *fs, const char *path);
// locked fat32_lock__ ->
static void fat32__free_cluster_chain__(struct fat32_fs_info *fs, u32 start_cl)
{
    if (!fs || start_cl < 2U)
        return;
    u32 cur = start_cl;
    u32 hops = 0;
    u32 max_hops = fs->total_clusters_ ? (fs->total_clusters_ + 2U) : 1048576U;
    while (cur >= 2U && cur < 0x0FFFFFF8U && hops++ < max_hops)
    {
        u32 next = fat32__fetch_next_cluster__(fs, cur);
        fat32__set_next_cluster__(fs, cur, 0);
        cur = next;
    }
}
// locked fat32_lock__ ->
static void fat32__open_cl_ref__(struct fat32_fs_info *fs, u32 start_cl)
{
    if (!fs || start_cl < 2U)
        return;
    int free_idx = -1;
    for (int i = 0; i < FAT32_OPEN_CL_MAX; i++)
    {
        if (fs->open_cl_[i].refs_ > 0 && fs->open_cl_[i].start_cl_ == start_cl)
        {
            fs->open_cl_[i].refs_++;
            return;
        }
        if (free_idx < 0 && fs->open_cl_[i].refs_ <= 0)
            free_idx = i;
    }
    if (free_idx >= 0)
    {
        fs->open_cl_[free_idx].start_cl_ = start_cl;
        fs->open_cl_[free_idx].refs_ = 1;
        fs->open_cl_[free_idx].is_unlinked_ = false;
    }
}
// locked fat32_lock__ ->
static bool is_fat32_open_cl_defer__(struct fat32_fs_info *fs, u32 start_cl)
{
    if (!fs || start_cl < 2U)
        return false;
    for (int i = 0; i < FAT32_OPEN_CL_MAX; i++)
    {
        if (fs->open_cl_[i].start_cl_ == start_cl && fs->open_cl_[i].refs_ > 0)
        {
            fs->open_cl_[i].is_unlinked_ = true;
            return true;
        }
    }
    return false;
}
// locked fat32_lock__ ->
static bool is_fat32_open_cl_unref__(struct fat32_fs_info *fs, u32 start_cl)
{
    if (!fs || start_cl < 2U)
        return false;
    for (int i = 0; i < FAT32_OPEN_CL_MAX; i++)
    {
        if (fs->open_cl_[i].start_cl_ == start_cl && fs->open_cl_[i].refs_ > 0)
        {
            fs->open_cl_[i].refs_--;
            bool was_unlinked = fs->open_cl_[i].is_unlinked_;
            if (fs->open_cl_[i].refs_ == 0)
            {
                fs->open_cl_[i].start_cl_ = 0;
                fs->open_cl_[i].is_unlinked_ = false;
                if (was_unlinked)
                    fat32__free_cluster_chain__(fs, start_cl);
            }
            return was_unlinked;
        }
    }
    return false;
}
// locked fat32_lock__ ->
static bool is_fat32_dir_ancestor__(struct fat32_fs_info *fs, u32 anc_cl, u32 desc_cl)
{
    if (anc_cl == desc_cl)
        return true;
    u32 cur = desc_cl;
    for (int hops = 0; hops < 64 && cur >= 2U && cur != fs->root_cluster_; hops++)
    {
        if (cur == anc_cl)
            return true;
        u32 next_up = 0;
        if (!is_fat32_grp_dir_ex__(fs, cur, "..", &next_up, 0, 0, 0, 0, 0))
            break;
        if (next_up == 0)
            next_up = fs->root_cluster_;
        if (next_up == cur)
            break;
        cur = next_up;
    }
    return cur == anc_cl;
}
// locked fat32_lock__ ->
static bool is_fat32_dir_empty__(struct fat32_fs_info *fs, u32 dir_cluster);
// locked fat32_lock__ ->
static int fat32__rename__(struct fat32_fs_info *fs, const char *old_path, const char *new_path)
{
    if (!is_fat32_write_allowed(fs))
        return -err_acces;
    u32 old_size = 0;
    u32 target_cluster = 0;
    bool is_dir = false;
    if (!is_fat32_resolve_path_ex__(fs, old_path, &target_cluster, &old_size, &is_dir, 0))
        return -err_noent;
    if (is_dir && target_cluster == fs->root_cluster_)
        return -err_busy;
    char p_path[256];
    int i = 0;
    int last_slash = -1;
    while (old_path[i] && i < 255)
    {
        p_path[i] = old_path[i];
        if (old_path[i] == '/')
            last_slash = i;
        i++;
    }
    p_path[i] = '\0';
    const char *old_filename = (last_slash != -1) ? (old_path + last_slash + 1) : old_path;
    u32 p_cluster_old = fs->root_cluster_;
    bool is_p_old_dir = true;
    if (last_slash != -1)
    {
        if (last_slash == 0)
            p_path[1] = '\0';
        else
            p_path[last_slash] = '\0';
        p_cluster_old = fat32__resolve_path__(fs, p_path, 0, &is_p_old_dir);
    }
    if (p_cluster_old == 0 || old_filename[0] == '\0')
        return -err_noent;
    if (!is_p_old_dir)
        return -err_notdir;
    char n_path[256];
    i = 0;
    int n_last_slash = -1;
    while (new_path[i] && i < 255)
    {
        n_path[i] = new_path[i];
        if (new_path[i] == '/')
            n_last_slash = i;
        i++;
    }
    n_path[i] = '\0';
    const char *new_filename = new_path;
    u32 p_cluster_new = fs->root_cluster_;
    bool is_p_new_dir = true;
    if (n_last_slash != -1)
    {
        new_filename = new_path + n_last_slash + 1;
        if (n_last_slash == 0)
            n_path[1] = '\0';
        else
            n_path[n_last_slash] = '\0';
        p_cluster_new = fat32__resolve_path__(fs, n_path, 0, &is_p_new_dir);
    }
    if (p_cluster_new == 0 || new_filename[0] == '\0')
        return -err_noent;
    if (!is_p_new_dir)
        return -err_notdir;
    if (is_dir && is_fat32_dir_ancestor__(fs, target_cluster, p_cluster_new))
        return -err_inval;
    bool dest_is_dir = false;
    u32 dest_cluster = 0;
    bool has_dest = is_fat32_resolve_path_ex__(fs, new_path, &dest_cluster, 0, &dest_is_dir, 0);
    if (has_dest)
    {
        if (p_cluster_old == p_cluster_new && is_fat32_name_match(old_filename, new_filename))
            return 0;
        if (target_cluster >= 2U && dest_cluster == target_cluster)
            return 0;
        if (is_dir && !dest_is_dir)
            return -err_notdir;
        if (!is_dir && dest_is_dir)
            return -err_isdir;
        if (dest_is_dir && !is_fat32_dir_empty__(fs, dest_cluster))
            return -err_notempty;
    }
    u32 cluster_size = (u32)fs->bpb_.sectors_per_cluster_ * fs->bpb_.bytes_per_sector_;
    u8 *cluster_buf = (u8 *)malloc_kern(cluster_size);
    if (!cluster_buf)
        return -err_nomem;
    u64 old_lba = 0;
    int old_off = -1;
    u32 scan_cluster = p_cluster_old;
    u32 scan_hops = 0;
    u32 max_hops = fs->total_clusters_ ? (fs->total_clusters_ + 2U) : 1048576U;
    char cur_lfn[260];
    memset(cur_lfn, 0, sizeof(cur_lfn));
    while (scan_cluster >= 2 && scan_cluster < 0x0FFFFFF8U && old_off < 0 && scan_hops++ < max_hops)
    {
        u64 lba = fat32__cluster_to_lba(fs, scan_cluster);
        if (lba == 0 || bcache__read_sects(fs->drive_, lba, fs->bpb_.sectors_per_cluster_, cluster_buf) != 0)
            break;
        for (int k = 0; k < fs->bpb_.sectors_per_cluster_ * fs->bpb_.bytes_per_sector_; k += 32)
        {
            struct fat32_dir_entry *entry = (struct fat32_dir_entry *)(cluster_buf + k);
            if (entry->name_[0] == 0x00)
                break;
            if ((u8)entry->name_[0] == 0xE5)
            {
                memset(cur_lfn, 0, sizeof(cur_lfn));
                continue;
            }
            if (entry->attr_ == FAT_ATTR_LFN)
            {
                struct fat32_lfn_entry *lfn = (struct fat32_lfn_entry *)entry;
                if (lfn->order_ & 0x40)
                    memset(cur_lfn, 0, sizeof(cur_lfn));
                fat32__decode_lfn_slot(lfn, cur_lfn, 256);
                continue;
            }
            if (entry->attr_ & FAT_ATTR_VOLUME_ID)
            {
                memset(cur_lfn, 0, sizeof(cur_lfn));
                continue;
            }
            if (cur_lfn[0] == '\0')
                fat32__parse_short_name(entry->name_, cur_lfn, entry->nt_reserved_);
            if (is_fat32_name_match(cur_lfn, old_filename))
            {
                old_lba = lba;
                old_off = k;
                break;
            }
            memset(cur_lfn, 0, sizeof(cur_lfn));
        }
        scan_cluster = fat32__fetch_next_cluster__(fs, scan_cluster);
    }
    if (old_off < 0 || old_lba == 0)
    {
        mfree_kern(cluster_buf);
        return -err_noent;
    }
    u8 target_attr = is_dir ? FAT_ATTR_DIRECTORY : 0;
    if (has_dest)
    {
        bool is_replaced = false;
        u32 dscan = p_cluster_new;
        u32 dhops = 0;
        memset(cur_lfn, 0, sizeof(cur_lfn));
        while (dscan >= 2U && dscan < 0x0FFFFFF8U && !is_replaced && dhops++ < max_hops)
        {
            u64 dlba = fat32__cluster_to_lba(fs, dscan);
            if (dlba == 0 || bcache__read_sects(fs->drive_, dlba, fs->bpb_.sectors_per_cluster_, cluster_buf) != 0)
                break;
            for (int k = 0; k < fs->bpb_.sectors_per_cluster_ * fs->bpb_.bytes_per_sector_; k += 32)
            {
                struct fat32_dir_entry *entry = (struct fat32_dir_entry *)(cluster_buf + k);
                if (entry->name_[0] == 0x00)
                    break;
                if ((u8)entry->name_[0] == 0xE5)
                {
                    memset(cur_lfn, 0, sizeof(cur_lfn));
                    continue;
                }
                if (entry->attr_ == FAT_ATTR_LFN)
                {
                    struct fat32_lfn_entry *lfn = (struct fat32_lfn_entry *)entry;
                    if (lfn->order_ & 0x40)
                        memset(cur_lfn, 0, sizeof(cur_lfn));
                    fat32__decode_lfn_slot(lfn, cur_lfn, 256);
                    continue;
                }
                if (entry->attr_ & FAT_ATTR_VOLUME_ID)
                {
                    memset(cur_lfn, 0, sizeof(cur_lfn));
                    continue;
                }
                if (cur_lfn[0] == '\0')
                    fat32__parse_short_name(entry->name_, cur_lfn, entry->nt_reserved_);
                if (is_fat32_name_match(cur_lfn, new_filename))
                {
                    entry->cluster_high_ = (u16)((target_cluster >> 16) & 0xFFFFU);
                    entry->cluster_low_ = (u16)(target_cluster & 0xFFFFU);
                    entry->file_size_ = is_dir ? 0U : old_size;
                    entry->attr_ = target_attr;
                    bcache__write_sects(fs->drive_, dlba, fs->bpb_.sectors_per_cluster_, cluster_buf);
                    is_replaced = true;
                    break;
                }
                memset(cur_lfn, 0, sizeof(cur_lfn));
            }
            dscan = fat32__fetch_next_cluster__(fs, dscan);
        }
        if (!is_replaced)
        {
            mfree_kern(cluster_buf);
            return -err_io;
        }
        if (dest_cluster >= 2U && !is_fat32_open_cl_defer__(fs, dest_cluster))
            fat32__free_cluster_chain__(fs, dest_cluster);
    }
    else
    {
        u32 res = fat32__create_entry_ext__(fs, p_cluster_new, new_filename, is_dir, target_cluster, old_size, target_attr, false);
        if (res == 0)
        {
            mfree_kern(cluster_buf);
            return -err_nospc;
        }
    }
    bcache__read_sects(fs->drive_, old_lba, fs->bpb_.sectors_per_cluster_, cluster_buf);
    struct fat32_dir_entry *old_ent = (struct fat32_dir_entry *)(cluster_buf + old_off);
    old_ent->name_[0] = (char)0xE5;
    int j = old_off - 32;
    while (j >= 0)
    {
        struct fat32_dir_entry *prev = (struct fat32_dir_entry *)(cluster_buf + j);
        if (prev->attr_ == FAT_ATTR_LFN)
            prev->name_[0] = (char)0xE5;
        else
            break;
        j -= 32;
    }
    bcache__write_sects(fs->drive_, old_lba, fs->bpb_.sectors_per_cluster_, cluster_buf);
    if (is_dir)
    {
        u64 lba = fat32__cluster_to_lba(fs, target_cluster);
        if (lba != 0 && bcache__read_sects(fs->drive_, lba, 1, cluster_buf) == 0)
        {
            for (int k = 0; k < fs->bpb_.bytes_per_sector_; k += 32)
            {
                struct fat32_dir_entry *entry = (struct fat32_dir_entry *)(cluster_buf + k);
                if (entry->name_[0] == '.' && entry->name_[1] == '.')
                {
                    u32 p_cl = (p_cluster_new == fs->root_cluster_) ? 0 : p_cluster_new;
                    entry->cluster_high_ = (u16)((p_cl >> 16) & 0xFFFFU);
                    entry->cluster_low_ = (u16)(p_cl & 0xFFFFU);
                    bcache__write_sects(fs->drive_, lba, 1, cluster_buf);
                    break;
                }
            }
        }
    }
    mfree_kern(cluster_buf);
    fat32__inval_cache__(fs);
    return 0;
}
// locked fat32_lock__ ->
static void fat32__update_file_sz__(struct fat32_fs_info *fs, u32 p_cluster, u32 cluster, const char *name, u32 new_size)
{
    if (!fs || (cluster < 2U && (!name || !name[0])))
        return;
    u32 cluster_size = (u32)fs->bpb_.sectors_per_cluster_ * fs->bpb_.bytes_per_sector_;
    u8 *cluster_buf = (u8 *)malloc_kern(cluster_size);
    if (!cluster_buf)
        return;
    u32 current_cluster = p_cluster;
    u32 hops = 0;
    u32 max_hops = fs->total_clusters_ ? (fs->total_clusters_ + 2U) : 1048576U;
    char cur_lfn[260];
    memset(cur_lfn, 0, sizeof(cur_lfn));
    while (current_cluster >= 2 && current_cluster < 0x0FFFFFF8U && hops++ < max_hops)
    {
        u64 lba = fat32__cluster_to_lba(fs, current_cluster);
        if (lba == 0 || bcache__read_sects(fs->drive_, lba, fs->bpb_.sectors_per_cluster_, cluster_buf) != 0)
            break;
        for (u32 i = 0; i < cluster_size; i += 32)
        {
            struct fat32_dir_entry *entry = (struct fat32_dir_entry *)(cluster_buf + i);
            if (entry->name_[0] == 0x00)
                break;
            if ((u8)entry->name_[0] == 0xE5)
            {
                memset(cur_lfn, 0, sizeof(cur_lfn));
                continue;
            }
            if (entry->attr_ == FAT_ATTR_LFN)
            {
                struct fat32_lfn_entry *lfn = (struct fat32_lfn_entry *)entry;
                if (lfn->order_ & 0x40)
                    memset(cur_lfn, 0, sizeof(cur_lfn));
                fat32__decode_lfn_slot(lfn, cur_lfn, 256);
                continue;
            }
            if (entry->attr_ & FAT_ATTR_VOLUME_ID)
            {
                memset(cur_lfn, 0, sizeof(cur_lfn));
                continue;
            }
            if (cur_lfn[0] == '\0')
                fat32__parse_short_name(entry->name_, cur_lfn, entry->nt_reserved_);
            u32 c = ((u32)entry->cluster_high_ << 16) | entry->cluster_low_;
            bool is_hit = (cluster >= 2U) ? (c == cluster) : (name && is_fat32_name_match(cur_lfn, name));
            if (is_hit)
            {
                entry->file_size_ = new_size;
                bcache__write_sects(fs->drive_, lba, fs->bpb_.sectors_per_cluster_, cluster_buf);
                mfree_kern(cluster_buf);
                return;
            }
            memset(cur_lfn, 0, sizeof(cur_lfn));
        }
        current_cluster = fat32__fetch_next_cluster__(fs, current_cluster);
    }
    mfree_kern(cluster_buf);
}
static int fat32__node_read(struct vfs_node *node, u64 off, u32 size, u8 *out_buf)
{
    if (!node || !node->ptr_)
        return -err_inval;
    struct fat32_file_handle *fh = (struct fat32_file_handle *)node->ptr_;
    struct fat32_fs_info *fs = fh->fs_;
    if (!fs)
        return -err_nodev;
    kmutex__lock(&fs->lock_);
    if (off >= node->size_)
    {
        kmutex__unlock(&fs->lock_);
        return 0;
    }
    if (off + size > node->size_)
        size = (u32)(node->size_ - off);
    u32 cluster_size = (u32)fs->bpb_.sectors_per_cluster_ * fs->bpb_.bytes_per_sector_;
    if (!fs->cached_buf_)
    {
        fs->cached_buf_ = (u8 *)malloc_kern(cluster_size);
        if (!fs->cached_buf_)
        {
            kmutex__unlock(&fs->lock_);
            return -err_nomem;
        }
    }
    u32 start_cluster_idx = (u32)(off / cluster_size);
    u32 cluster_off = (u32)(off % cluster_size);
    u32 current_cluster = fh->start_cluster_;
    u32 max_hops = fs->total_clusters_ ? (fs->total_clusters_ + 2U) : 1048576U;
    if (current_cluster < 2U || current_cluster >= fs->total_clusters_ + 2U)
    {
        kmutex__unlock(&fs->lock_);
        return 0;
    }
    for (u32 i = 0; i < start_cluster_idx; i++)
    {
        if (i >= max_hops)
        {
            kmutex__unlock(&fs->lock_);
            return -err_io;
        }
        current_cluster = fat32__fetch_next_cluster__(fs, current_cluster);
        if (current_cluster < 2U || current_cluster >= 0x0FFFFFF8U || current_cluster >= fs->total_clusters_ + 2U)
        {
            kmutex__unlock(&fs->lock_);
            return 0;
        }
    }
    u32 bytes_read = 0;
    u32 hops = 0;
    while (bytes_read < size && hops++ < max_hops)
    {
        u32 chunk = cluster_size - cluster_off;
        if (chunk > size - bytes_read)
            chunk = size - bytes_read;
        u64 current_lba = fat32__cluster_to_lba(fs, current_cluster);
        if (current_lba == 0)
            break;
        if (current_cluster != fs->cached_cl_)
        {
            u32 cur_cl_start = (u32)(off - cluster_off + bytes_read);
            u32 left_in_file = node->size_ > (u64)cur_cl_start ? (u32)(node->size_ - (u64)cur_cl_start) : 0;
            u32 secs_to_read = fs->bpb_.sectors_per_cluster_;
            if (left_in_file < cluster_size)
                secs_to_read = (left_in_file + 511U) / 512U;
            if (secs_to_read == 0)
                secs_to_read = 1;
            if (bcache__read_sects(fs->drive_, current_lba, (u8)secs_to_read, fs->cached_buf_) != 0)
            {
                kmutex__unlock(&fs->lock_);
                return bytes_read > 0 ? (int)bytes_read : -err_io;
            }
            if (secs_to_read * 512U < cluster_size)
                memset(fs->cached_buf_ + (secs_to_read * 512U), 0, cluster_size - (secs_to_read * 512U));
            fs->cached_cl_ = current_cluster;
        }
        memcpy(out_buf + bytes_read, fs->cached_buf_ + cluster_off, chunk);
        bytes_read += chunk;
        cluster_off = 0;
        if (bytes_read < size)
        {
            current_cluster = fat32__fetch_next_cluster__(fs, current_cluster);
            if (current_cluster < 2U || current_cluster >= 0x0FFFFFF8U || current_cluster >= fs->total_clusters_ + 2U)
                break;
        }
    }
    kmutex__unlock(&fs->lock_);
    return (int)bytes_read;
}
static int fat32__node_write(struct vfs_node *node, u64 off, u32 size, const u8 *buf)
{
    if (size == 0)
        return 0;
    if (!node || !node->ptr_)
        return -err_inval;
    struct fat32_file_handle *fh = (struct fat32_file_handle *)node->ptr_;
    struct fat32_fs_info *fs = fh->fs_;
    if (!fs)
        return -err_nodev;
    kmutex__lock(&fs->lock_);
    if (node->flags_ & O_APPEND)
    {
        off = node->size_;
        node->position_ = node->size_;
    }
    if (off > 0xFFFFFFFFULL || size > 0xFFFFFFFFULL - off)
    {
        kmutex__unlock(&fs->lock_);
        return -err_fbig;
    }
    fs->cached_cl_ = 0xFFFFFFFFU;
    fat32__inval_cache__(fs);
    u32 cluster_size = (u32)fs->bpb_.sectors_per_cluster_ * fs->bpb_.bytes_per_sector_;
    u32 current_cluster = fh->start_cluster_;
    if (current_cluster < 2U || current_cluster >= fs->total_clusters_ + 2U)
    {
        kmutex__unlock(&fs->lock_);
        return -err_io;
    }
    u32 skip_clusters = (u32)(off / cluster_size);
    u32 cluster_off = (u32)(off % cluster_size);
    u32 max_hops = fs->total_clusters_ ? (fs->total_clusters_ + 2U) : 1048576U;
    if (skip_clusters >= max_hops)
    {
        kmutex__unlock(&fs->lock_);
        return -err_nospc;
    }
    for (u32 i = 0; i < skip_clusters; i++)
    {
        u32 next = fat32__fetch_next_cluster__(fs, current_cluster);
        if (next >= 0x0FFFFFF8U || next <= 1)
        {
            next = fat32__alloc_cluster__(fs);
            if (!next)
            {
                kmutex__unlock(&fs->lock_);
                return -err_nospc;
            }
            fat32__set_next_cluster__(fs, current_cluster, next);
        }
        current_cluster = next;
    }
    u8 *temp = (u8 *)malloc_kern(cluster_size);
    if (!temp)
    {
        kmutex__unlock(&fs->lock_);
        return -err_nomem;
    }
    u32 bytes_written = 0;
    u32 whops = 0;
    while (bytes_written < size && whops++ < max_hops)
    {
        u32 bytes_to_copy = cluster_size - cluster_off;
        if (bytes_to_copy > size - bytes_written)
            bytes_to_copy = size - bytes_written;
        u64 lba = fat32__cluster_to_lba(fs, current_cluster);
        if (lba == 0)
            break;
        if (bytes_to_copy < cluster_size)
        {
            if (bcache__read_sects(fs->drive_, lba, fs->bpb_.sectors_per_cluster_, temp) != 0)
                break;
        }
        memcpy(temp + cluster_off, buf + bytes_written, bytes_to_copy);
        if (bcache__write_sects(fs->drive_, lba, fs->bpb_.sectors_per_cluster_, temp) != 0)
            break;
        bytes_written += bytes_to_copy;
        cluster_off = 0;
        if (bytes_written < size)
        {
            u32 next = fat32__fetch_next_cluster__(fs, current_cluster);
            if (next >= 0x0FFFFFF8U || next <= 1)
            {
                next = fat32__alloc_cluster__(fs);
                if (!next)
                    break;
                fat32__set_next_cluster__(fs, current_cluster, next);
            }
            current_cluster = next;
        }
    }
    mfree_kern(temp);
    u32 new_size = (u32)(off + bytes_written);
    if (new_size > node->size_)
    {
        node->size_ = new_size;
        u32 p_cluster = fh->p_cluster_ ? fh->p_cluster_ : fs->root_cluster_;
        fat32__update_file_sz__(fs, p_cluster, fh->start_cluster_, fh->name_, new_size);
    }
    kmutex__unlock(&fs->lock_);
    return (bytes_written > 0) ? (int)bytes_written : -err_nospc;
}
static void fat32__node_close(struct vfs_node *node)
{
    if (!node || !node->ptr_)
        return;
    struct fat32_file_handle *fh = (struct fat32_file_handle *)node->ptr_;
    struct fat32_fs_info *fs = fh->fs_;
    if (fs)
    {
        kmutex__lock(&fs->lock_);
        bool was_unlinked = is_fat32_open_cl_unref__(fs, fh->start_cluster_);
        if (!was_unlinked && (node->flags_ & (O_WRONLY | O_RDWR | O_CREAT | O_TRUNC)))
        {
            u32 p_cluster = fh->p_cluster_ ? fh->p_cluster_ : fs->root_cluster_;
            fat32__update_file_sz__(fs, p_cluster, fh->start_cluster_, fh->name_, (u32)node->size_);
        }
        fat32__inval_cache__(fs);
        kmutex__unlock(&fs->lock_);
    }
    mfree_kern(fh);
    node->ptr_ = 0;
}
// locked fat32_lock__ ->
static u32 fat32__assign_zero_cluster__(struct fat32_fs_info *fs, u32 p_cluster, u32 target_ino)
{
    u32 new_cl = fat32__alloc_cluster__(fs);
    if (!new_cl)
        return 0;
    u8 *sector_buf = (u8 *)malloc_kern(fs->bpb_.bytes_per_sector_);
    if (!sector_buf)
    {
        fat32__set_next_cluster__(fs, new_cl, 0);
        return 0;
    }
    u32 current_cluster = p_cluster;
    u32 entry_seq = 0;
    u32 hops = 0;
    u32 max_hops = fs->total_clusters_ ? (fs->total_clusters_ + 2U) : 1048576U;
    while (current_cluster >= 2U && current_cluster < 0x0FFFFFF8U && hops++ < max_hops)
    {
        u64 lba = fat32__cluster_to_lba(fs, current_cluster);
        if (lba == 0)
            break;
        for (int s = 0; s < fs->bpb_.sectors_per_cluster_; s++)
        {
            if (bcache__read_sects(fs->drive_, lba + (u64)s, 1, sector_buf) != 0)
            {
                mfree_kern(sector_buf);
                fat32__set_next_cluster__(fs, new_cl, 0);
                return 0;
            }
            for (int off = 0; off < fs->bpb_.bytes_per_sector_; off += 32)
            {
                struct fat32_dir_entry *entry = (struct fat32_dir_entry *)(sector_buf + off);
                u32 seq = ++entry_seq;
                if (entry->name_[0] == 0x00)
                {
                    mfree_kern(sector_buf);
                    fat32__set_next_cluster__(fs, new_cl, 0);
                    return 0;
                }
                if ((u8)entry->name_[0] == 0xE5 || entry->attr_ == FAT_ATTR_LFN)
                    continue;
                u32 cl = ((u32)entry->cluster_high_ << 16) | entry->cluster_low_;
                u32 ino = (cl >= 2U) ? cl : (0x80000000U | ((p_cluster & 0xFFFFU) << 12) | (seq & 0xFFFU));
                if (cl == 0 && ino == target_ino)
                {
                    entry->cluster_high_ = (u16)((new_cl >> 16) & 0xFFFFU);
                    entry->cluster_low_ = (u16)(new_cl & 0xFFFFU);
                    bcache__write_sects(fs->drive_, lba + (u64)s, 1, sector_buf);
                    mfree_kern(sector_buf);
                    fat32__inval_cache__(fs);
                    return new_cl;
                }
            }
        }
        current_cluster = fat32__fetch_next_cluster__(fs, current_cluster);
    }
    mfree_kern(sector_buf);
    fat32__set_next_cluster__(fs, new_cl, 0);
    return 0;
}
// locked fat32_lock__ ->
static int fat32__open_node__(struct fat32_fs_info *fs, const char *path, int flags, struct vfs_node **out_node)
{
    if ((flags & (O_WRONLY | O_RDWR | O_CREAT | O_TRUNC | O_APPEND)) != 0 &&
        !is_fat32_write_allowed(fs))
        return -err_acces;
    u32 file_size = 0;
    u32 start_cluster = 0;
    u32 file_ino = 0;
    bool is_dir = false;
    bool is_found = is_fat32_resolve_path_ex__(fs, path, &start_cluster, &file_size, &is_dir, &file_ino);
    char p_path[256];
    int i = 0;
    int last_slash = -1;
    while (path[i] && i < 255)
    {
        p_path[i] = path[i];
        if (path[i] == '/')
            last_slash = i;
        i++;
    }
    p_path[i] = '\0';
    const char *filename = path;
    u32 p_cluster = fs->root_cluster_;
    bool is_p_dir = true;
    if (last_slash != -1)
    {
        filename = path + last_slash + 1;
        if (last_slash == 0)
            p_path[1] = '\0';
        else
            p_path[last_slash] = '\0';
        p_cluster = fat32__resolve_path__(fs, p_path, 0, &is_p_dir);
    }
    if (!is_found)
    {
        if (flags & O_CREAT)
        {
            if (p_cluster == 0)
                return -err_noent;
            if (!is_p_dir)
                return -err_notdir;
            start_cluster = fat32__create_entry__(fs, p_cluster, filename, false);
            if (start_cluster == 0)
                return -err_nospc;
            file_ino = start_cluster;
            file_size = 0;
            fat32__inval_cache__(fs);
        }
        else
        {
            return -err_noent;
        }
    }
    else
    {
        if ((flags & (O_CREAT | O_EXCL)) == (O_CREAT | O_EXCL))
            return -err_exist;
        if (is_dir)
        {
            if (flags & (O_WRONLY | O_RDWR | O_TRUNC | O_APPEND | O_CREAT))
                return -err_isdir;
            struct vfs_node *dnode = (struct vfs_node *)malloc_kern(sizeof(struct vfs_node));
            if (!dnode)
                return -err_nomem;
            memset(dnode, 0, sizeof(struct vfs_node));
            strncpy(dnode->name_, filename[0] ? filename : "/", sizeof(dnode->name_) - 1);
            dnode->flags_ = (u32)flags;
            dnode->mode_ = 0040755U;
            dnode->inode_ = file_ino ? file_ino : start_cluster;
            dnode->refcount_ = 1;
            *out_node = dnode;
            return 0;
        }
        if (start_cluster == 0 && (flags & (O_WRONLY | O_RDWR)))
        {
            start_cluster = fat32__assign_zero_cluster__(fs, p_cluster, file_ino);
            if (start_cluster == 0)
                return -err_nospc;
            file_ino = start_cluster;
        }
        if ((flags & O_TRUNC) && start_cluster >= 2U)
        {
            u32 next = fat32__fetch_next_cluster__(fs, start_cluster);
            fat32__set_next_cluster__(fs, start_cluster, 0x0FFFFFFFU);
            u32 current = next;
            u32 thops = 0;
            u32 tmax = fs->total_clusters_ ? (fs->total_clusters_ + 2U) : 1048576U;
            while (current >= 2U && current < 0x0FFFFFF8U && current < fs->total_clusters_ + 2U && thops++ < tmax)
            {
                u32 n = fat32__fetch_next_cluster__(fs, current);
                fat32__set_next_cluster__(fs, current, 0);
                current = n;
            }
            file_size = 0;
            fat32__update_file_sz__(fs, p_cluster, start_cluster, filename, 0);
            fat32__inval_cache__(fs);
        }
    }
    char token[65];
    int t_idx = 0;
    while (filename[t_idx] && t_idx < 64)
    {
        token[t_idx] = filename[t_idx];
        t_idx++;
    }
    token[t_idx] = '\0';
    struct fat32_file_handle *fh = (struct fat32_file_handle *)malloc_kern(sizeof(*fh));
    if (!fh)
        return -err_nomem;
    fh->fs_ = fs;
    fh->p_cluster_ = p_cluster;
    fh->start_cluster_ = (start_cluster >= 2U && start_cluster < fs->total_clusters_ + 2U) ? start_cluster : 0U;
    strncpy(fh->name_, filename, sizeof(fh->name_) - 1);
    fh->name_[sizeof(fh->name_) - 1] = '\0';
    struct vfs_node *node = (struct vfs_node *)malloc_kern(sizeof(struct vfs_node));
    if (!node)
    {
        mfree_kern(fh);
        return -err_nomem;
    }
    memset(node, 0, sizeof(struct vfs_node));
    strcpy(node->name_, token);
    node->flags_ = (u32)flags;
    node->size_ = file_size;
    node->inode_ = start_cluster >= 2U ? start_cluster : file_ino;
    node->position_ = 0;
    node->refcount_ = 1;
    node->read_ = fat32__node_read;
    node->write_ = fat32__node_write;
    node->close_ = fat32__node_close;
    node->ptr_ = fh;
    fat32__open_cl_ref__(fs, fh->start_cluster_);
    *out_node = node;
    return 0;
}
// locked fat32_lock__ ->
static int fat32__mkdir__(struct fat32_fs_info *fs, const char *path)
{
    if (!is_fat32_write_allowed(fs))
        return -err_acces;
    char p_path[256];
    int i = 0;
    int last_slash = -1;
    while (path[i] && i < 255)
    {
        p_path[i] = path[i];
        if (path[i] == '/')
            last_slash = i;
        i++;
    }
    p_path[i] = '\0';
    const char *filename = path;
    u32 p_cluster = fs->root_cluster_;
    bool is_p_dir = true;
    if (last_slash != -1)
    {
        filename = path + last_slash + 1;
        if (last_slash == 0)
            p_path[1] = '\0';
        else
            p_path[last_slash] = '\0';
        p_cluster = fat32__resolve_path__(fs, p_path, 0, &is_p_dir);
    }
    if (p_cluster == 0)
        return -err_noent;
    if (!is_p_dir)
        return -err_notdir;
    u32 dummy_size = 0;
    bool dummy_dir = false;
    if (fat32__resolve_path__(fs, path, &dummy_size, &dummy_dir) != 0)
        return -err_exist;
    u32 cluster = fat32__create_entry__(fs, p_cluster, filename, true);
    if (cluster == 0)
        return -err_nospc;
    fat32__inval_cache__(fs);
    return 0;
}
// locked fat32_lock__ ->
static bool is_fat32_dir_empty__(struct fat32_fs_info *fs, u32 dir_cluster)
{
    if (dir_cluster < 2)
        return false;
    u8 *sector_buf = (u8 *)malloc_kern(fs->bpb_.bytes_per_sector_);
    if (!sector_buf)
        return false;
    u32 current_cluster = dir_cluster;
    u32 hops = 0;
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
                struct fat32_dir_entry *entry = (struct fat32_dir_entry *)(sector_buf + i);
                if (entry->name_[0] == 0x00)
                {
                    mfree_kern(sector_buf);
                    return true;
                }
                if ((u8)entry->name_[0] == 0xE5)
                    continue;
                if (entry->attr_ & FAT_ATTR_VOLUME_ID)
                    continue;
                if (entry->attr_ == FAT_ATTR_LFN)
                    continue;
                if (entry->name_[0] == '.' &&
                    (entry->name_[1] == ' ' || (entry->name_[1] == '.' && entry->name_[2] == ' ')))
                    continue;
                mfree_kern(sector_buf);
                return false;
            }
        }
        current_cluster = fat32__fetch_next_cluster__(fs, current_cluster);
    }
    mfree_kern(sector_buf);
    return true;
}
// locked fat32_lock__ ->
static int fat32__unlink__(struct fat32_fs_info *fs, const char *path)
{
    if (!is_fat32_write_allowed(fs))
        return -err_acces;
    u32 file_size = 0;
    u32 target_cluster = 0;
    bool is_dir = false;
    if (!is_fat32_resolve_path_ex__(fs, path, &target_cluster, &file_size, &is_dir, 0))
        return -err_noent;
    if (is_dir && target_cluster == fs->root_cluster_)
        return -err_busy;
    if (is_dir && !is_fat32_dir_empty__(fs, target_cluster))
        return -err_notempty;
    char p_path[256];
    int i = 0;
    int last_slash = -1;
    while (path[i] && i < 255)
    {
        p_path[i] = path[i];
        if (path[i] == '/')
            last_slash = i;
        i++;
    }
    p_path[i] = '\0';
    const char *target_name = (last_slash != -1) ? (path + last_slash + 1) : path;
    u32 p_cluster = fs->root_cluster_;
    if (last_slash != -1)
    {
        if (last_slash == 0)
            p_path[1] = '\0';
        else
            p_path[last_slash] = '\0';
        p_cluster = fat32__resolve_path__(fs, p_path, 0, 0);
    }
    if (p_cluster == 0 || target_name[0] == '\0')
        return -err_noent;
    u32 cluster_size = (u32)fs->bpb_.sectors_per_cluster_ * fs->bpb_.bytes_per_sector_;
    u8 *cluster_buf = (u8 *)malloc_kern(cluster_size);
    if (!cluster_buf)
        return -err_nomem;
    u32 current_cluster = p_cluster;
    bool deleted = false;
    u32 hops = 0;
    u32 max_hops = fs->total_clusters_ ? (fs->total_clusters_ + 2U) : 1048576U;
    char cur_lfn[260];
    memset(cur_lfn, 0, sizeof(cur_lfn));
    while (current_cluster >= 2 && current_cluster < 0x0FFFFFF8U && !deleted && hops++ < max_hops)
    {
        u64 lba = fat32__cluster_to_lba(fs, current_cluster);
        if (lba == 0 || bcache__read_sects(fs->drive_, lba, fs->bpb_.sectors_per_cluster_, cluster_buf) != 0)
            break;
        for (int k = 0; k < fs->bpb_.sectors_per_cluster_ * fs->bpb_.bytes_per_sector_; k += 32)
        {
            struct fat32_dir_entry *entry = (struct fat32_dir_entry *)(cluster_buf + k);
            if (entry->name_[0] == 0x00)
                break;
            if ((u8)entry->name_[0] == 0xE5)
            {
                memset(cur_lfn, 0, sizeof(cur_lfn));
                continue;
            }
            if (entry->attr_ == FAT_ATTR_LFN)
            {
                struct fat32_lfn_entry *lfn = (struct fat32_lfn_entry *)entry;
                if (lfn->order_ & 0x40)
                    memset(cur_lfn, 0, sizeof(cur_lfn));
                fat32__decode_lfn_slot(lfn, cur_lfn, 256);
                continue;
            }
            if (entry->attr_ & FAT_ATTR_VOLUME_ID)
            {
                memset(cur_lfn, 0, sizeof(cur_lfn));
                continue;
            }
            if (cur_lfn[0] == '\0')
                fat32__parse_short_name(entry->name_, cur_lfn, entry->nt_reserved_);
            if (is_fat32_name_match(cur_lfn, target_name))
            {
                entry->name_[0] = (char)0xE5;
                int j = k - 32;
                while (j >= 0)
                {
                    struct fat32_dir_entry *prev = (struct fat32_dir_entry *)(cluster_buf + j);
                    if (prev->attr_ == FAT_ATTR_LFN)
                        prev->name_[0] = (char)0xE5;
                    else
                        break;
                    j -= 32;
                }
                bcache__write_sects(fs->drive_, lba, fs->bpb_.sectors_per_cluster_, cluster_buf);
                deleted = true;
                break;
            }
            memset(cur_lfn, 0, sizeof(cur_lfn));
        }
        current_cluster = fat32__fetch_next_cluster__(fs, current_cluster);
    }
    mfree_kern(cluster_buf);
    if (!deleted)
        return -err_noent;
    if (target_cluster >= 2U && !is_fat32_open_cl_defer__(fs, target_cluster))
        fat32__free_cluster_chain__(fs, target_cluster);
    fat32__inval_cache__(fs);
    return 0;
}
static int fat32__vfs_mount(int drive, struct vfs_mount *mount)
{
    if (!mount)
        return -err_inval;
    struct fat32_fs_info *fs = (struct fat32_fs_info *)malloc_kern(sizeof(*fs));
    if (!fs)
        return -err_nomem;
    memset(fs, 0, sizeof(*fs));
    int res = fat32__init_fs__(fs, drive);
    if (res != 0)
    {
        mfree_kern(fs);
        return res;
    }
    fs->mount_uid_ = (cur_task && cur_task->is_ring3_) ? (u32)cur_task->euid_ : 0U;
    mount->fs_data_ = fs;
    return 0;
}
static void fat32__flush_fsinfo__(struct fat32_fs_info *fs)
{
    if (!fs || !fs->has_fsinfo_ || fs->bpb_.fs_info_sector_ == 0 || fs->bpb_.fs_info_sector_ >= fs->bpb_.reserved_sectors_)
        return;
    u8 fsi[512];
    if (bcache__read_sects(fs->drive_, fs->bpb_.fs_info_sector_, 1, fsi) != 0)
        return;
    if (*(const u32 *)(fsi + 0) != 0x41615252U || *(const u32 *)(fsi + 484) != 0x61417272U || *(const u32 *)(fsi + 508) != 0xAA550000U)
        return;
    *(u32 *)(fsi + 488) = fs->free_clusters_;
    *(u32 *)(fsi + 492) = fs->next_free_hint_;
    bcache__write_sects(fs->drive_, fs->bpb_.fs_info_sector_, 1, fsi);
}
static void fat32__vfs_sync(struct vfs_mount *mount)
{
    if (!mount || !mount->fs_data_)
        return;
    struct fat32_fs_info *fs = (struct fat32_fs_info *)mount->fs_data_;
    kmutex__lock(&fs->lock_);
    fat32__flush_fsinfo__(fs);
    int drv = fs->drive_;
    kmutex__unlock(&fs->lock_);
    if (drv >= 0)
        bcache__flush_drive(drv);
}
static void fat32__vfs_unmount(struct vfs_mount *mount)
{
    if (!mount || !mount->fs_data_)
        return;
    struct fat32_fs_info *fs = (struct fat32_fs_info *)mount->fs_data_;
    mount->fs_data_ = 0;
    int flush_drv = fs ? fs->drive_ : -1;
    if (fs)
    {
        for (int i = 0; i < FAT32_OPEN_CL_MAX; i++)
        {
            if (fs->open_cl_[i].refs_ > 0 && fs->open_cl_[i].is_unlinked_ && fs->open_cl_[i].start_cl_ >= 2U)
                fat32__free_cluster_chain__(fs, fs->open_cl_[i].start_cl_);
            fs->open_cl_[i].refs_ = 0;
            fs->open_cl_[i].start_cl_ = 0;
            fs->open_cl_[i].is_unlinked_ = false;
        }
        fat32__flush_fsinfo__(fs);
        if (fs->cached_buf_)
            mfree_kern(fs->cached_buf_);
        mfree_kern(fs);
    }
    if (flush_drv >= 0)
    {
        bcache__flush_drive(flush_drv);
        blk__flush(flush_drv);
    }
}
static int fat32__vfs_open_node(struct vfs_mount *mount, const char *path, int flags, struct vfs_node **out_node)
{
    if (!mount || !mount->fs_data_)
        return -err_nodev;
    struct fat32_fs_info *fs = (struct fat32_fs_info *)mount->fs_data_;
    kmutex__lock(&fs->lock_);
    int res = fat32__open_node__(fs, path, flags, out_node);
    kmutex__unlock(&fs->lock_);
    return res;
}
static int fat32__vfs_readdir_off(struct vfs_mount *mount, const char *path, u64 offset, struct vfs_dirent *entries, int max_entries)
{
    if (!mount || !mount->fs_data_)
        return -err_nodev;
    if (!entries || max_entries <= 0)
        return -err_inval;
    if (max_entries > 4096)
        max_entries = 4096;
    struct fat32_dirent_info *fat_entries =
        (struct fat32_dirent_info *)malloc_kern((usize)max_entries * sizeof(struct fat32_dirent_info));
    if (!fat_entries)
        return -err_nomem;
    struct fat32_fs_info *fs = (struct fat32_fs_info *)mount->fs_data_;
    kmutex__lock(&fs->lock_);
    int count = fat32__list_dir_off__(fs, path, offset, fat_entries, max_entries);
    kmutex__unlock(&fs->lock_);
    if (count > 0)
    {
        for (int i = 0; i < count; i++)
        {
            int k = 0;
            while (fat_entries[i].name_[k] && k < 255)
            {
                entries[i].name_[k] = fat_entries[i].name_[k];
                k++;
            }
            entries[i].name_[k] = '\0';
            entries[i].size_ = fat_entries[i].size_;
            entries[i].is_dir_ = fat_entries[i].is_dir_;
        }
    }
    mfree_kern(fat_entries);
    return count;
}
static int fat32__vfs_readdir(struct vfs_mount *mount, const char *path, struct vfs_dirent *entries, int max_entries)
{
    return fat32__vfs_readdir_off(mount, path, 0, entries, max_entries);
}
static int fat32__vfs_mkdir(struct vfs_mount *mount, const char *path)
{
    if (!mount || !mount->fs_data_)
        return -err_nodev;
    struct fat32_fs_info *fs = (struct fat32_fs_info *)mount->fs_data_;
    kmutex__lock(&fs->lock_);
    int res = fat32__mkdir__(fs, path);
    kmutex__unlock(&fs->lock_);
    return res;
}
static int fat32__vfs_unlink(struct vfs_mount *mount, const char *path)
{
    if (!mount || !mount->fs_data_)
        return -err_nodev;
    struct fat32_fs_info *fs = (struct fat32_fs_info *)mount->fs_data_;
    kmutex__lock(&fs->lock_);
    int res = fat32__unlink__(fs, path);
    kmutex__unlock(&fs->lock_);
    return res;
}
static int fat32__vfs_rename(struct vfs_mount *mount, const char *old_path, const char *new_path)
{
    if (!mount || !mount->fs_data_)
        return -err_nodev;
    struct fat32_fs_info *fs = (struct fat32_fs_info *)mount->fs_data_;
    kmutex__lock(&fs->lock_);
    int res = fat32__rename__(fs, old_path, new_path);
    kmutex__unlock(&fs->lock_);
    return res;
}
static int fat32__vfs_stat(struct vfs_mount *mount, const char *path, struct stat *out_st)
{
    if (!mount || !mount->fs_data_ || !out_st)
        return -err_inval;
    struct fat32_fs_info *fs = (struct fat32_fs_info *)mount->fs_data_;
    kmutex__lock(&fs->lock_);
    u32 size = 0;
    u32 cluster = 0;
    u32 ino = 0;
    bool is_dir = false;
    bool is_found = is_fat32_resolve_path_ex__(fs, path, &cluster, &size, &is_dir, &ino);
    kmutex__unlock(&fs->lock_);
    if (!is_found)
        return -err_noent;
    out_st->size_ = size;
    out_st->is_dir_ = is_dir ? 1 : 0;
    out_st->mode_ = is_dir ? (0040000U | 0755U) : (0100000U | 0644U);
    out_st->uid_ = fs->mount_uid_;
    out_st->gid_ = 0;
    out_st->mtime_ = 0;
    out_st->st_ino_ = ino ? ino : 2U;
    return 0;
}
static int fat32__vfs_statvfs(struct vfs_mount *mount, u64 *out_bsize, u64 *out_blocks, u64 *out_bfree, u64 *out_bavail, u64 *out_files, u64 *out_ffree)
{
    if (!mount || !mount->fs_data_)
        return -err_nodev;
    struct fat32_fs_info *fs = (struct fat32_fs_info *)mount->fs_data_;
    kmutex__lock(&fs->lock_);
    u64 bsize = (u64)fs->bpb_.bytes_per_sector_ * fs->bpb_.sectors_per_cluster_;
    if (out_bsize)
        *out_bsize = bsize;
    if (out_blocks)
        *out_blocks = fs->total_clusters_;
    if (out_bfree)
        *out_bfree = fs->free_clusters_;
    if (out_bavail)
        *out_bavail = fs->free_clusters_;
    if (out_files)
        *out_files = 0;
    if (out_ffree)
        *out_ffree = 0;
    kmutex__unlock(&fs->lock_);
    return 0;
}
static int fat32__vfs_canon_path(struct vfs_mount *mount, const char *path, char *out_buf, int out_cap)
{
    if (!mount || !mount->fs_data_ || !path || !out_buf)
        return -err_inval;
    struct fat32_fs_info *fs = (struct fat32_fs_info *)mount->fs_data_;
    kmutex__lock(&fs->lock_);
    int res = fat32__canon_path__(fs, path, out_buf, out_cap);
    kmutex__unlock(&fs->lock_);
    return res;
}
struct vfs_fs_ops fat32_fs_ops__ =
{
    .name_ = "fat32",
    .mount_ = fat32__vfs_mount,
    .unmount_ = fat32__vfs_unmount,
    .sync_ = fat32__vfs_sync,
    .open_node_ = fat32__vfs_open_node,
    .readdir_ = fat32__vfs_readdir,
    .readdir_off_ = fat32__vfs_readdir_off,
    .mkdir_ = fat32__vfs_mkdir,
    .unlink_ = fat32__vfs_unlink,
    .rename_ = fat32__vfs_rename,
    .stat_ = fat32__vfs_stat,
    .statvfs_ = fat32__vfs_statvfs,
    .canon_path_ = fat32__vfs_canon_path
};

// end