// fat32_write.inc
// last updated: 19/11/2026
static u32 fat32__alloc_cluster(void)
{
    u8 *fat_buf = (u8 *)malloc_kern(bpb__.bytes_per_sector_);
    if (!fat_buf) return 0;
    u32 fat_start_lba = bpb__.hidden_sectors_ + bpb__.reserved_sectors_;
    u32 total_clusters = bpb__.total_sectors_32_ / bpb__.sectors_per_cluster_;
    u32 cluster_size = (u32)bpb__.sectors_per_cluster_ * bpb__.bytes_per_sector_;
    for (u32 i = 2; i < total_clusters; i++)
    {
        u32 fat_off = i * 4;
        u32 fat_sec = fat_start_lba + (fat_off / bpb__.bytes_per_sector_);
        u32 ent_off = fat_off % bpb__.bytes_per_sector_;
        blk__read_sects(cur_drive__, fat_sec, 1, fat_buf, false);
        u32 val = *(u32 *)(fat_buf + ent_off);
        val &= 0x0FFFFFFFU;
        if (val == 0)
        {
            u32 new_val = 0x0FFFFFFFU;
            *(u32 *)(fat_buf + ent_off) = (*(u32 *)(fat_buf + ent_off) & 0xF0000000U) | new_val;
            blk__write_sects(cur_drive__, fat_sec, 1, fat_buf);
            if (cached_fat_sec__ == fat_sec) cached_fat_sec__ = 0xFFFFFFFFU;
            u8 *zero_buf = (u8 *)malloc_kern(cluster_size);
            if (zero_buf)
            {
                memset(zero_buf, 0, cluster_size);
                blk__write_sects(cur_drive__, fat32__cluster_to_lba(i), bpb__.sectors_per_cluster_, zero_buf);
                mfree_kern(zero_buf);
            }
            mfree_kern(fat_buf);
            return i;
        }
    }
    mfree_kern(fat_buf);
    return 0;
}
static void fat32__set_next_cluster(u32 cluster, u32 next_cluster)
{
    u8 *fat_buf = (u8 *)malloc_kern(bpb__.bytes_per_sector_);
    if (!fat_buf) return;
    u32 fat_start_lba = bpb__.hidden_sectors_ + bpb__.reserved_sectors_;
    u32 fat_off = cluster * 4;
    u32 fat_sec = fat_start_lba + (fat_off / bpb__.bytes_per_sector_);
    u32 ent_off = fat_off % bpb__.bytes_per_sector_;
    blk__read_sects(cur_drive__, fat_sec, 1, fat_buf, false);
    *(u32 *)(fat_buf + ent_off) = (*(u32 *)(fat_buf + ent_off) & 0xF0000000U) | (next_cluster & 0x0FFFFFFFU);
    blk__write_sects(cur_drive__, fat_sec, 1, fat_buf);

    if (cached_fat_sec__ == fat_sec) cached_fat_sec__ = 0xFFFFFFFFU;

    mfree_kern(fat_buf);
}
static u8 fat32__lfn_checksum(const u8 *short_name)
{
    u8 sum = 0;
    for (int i = 0; i < 11; i++)
        sum = (u8)((((sum & 1) << 7) | ((sum & 0xFE) >> 1)) + short_name[i]);
    return sum;
}
static u32 fat32__create_entry_ext(u32 parent_cluster, const char *name, bool is_dir, u32 existing_cluster, u32 existing_size, u8 existing_attr, bool init_dir_dots)
{
    u32 cluster;
    if (existing_cluster == 0)
    {
        cluster = fat32__alloc_cluster();
        if (cluster == 0) return 0;
    }
    else
    {
        cluster = existing_cluster;
    }
    u8 short_name[11] = {' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' '};
    int dot_idx = -1;
    int name_len = strlen(name);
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
        if (c == ' ' || c == '.') continue;
        if (c >= 'a' && c <= 'z') c -= 32;
        short_name[s_pos++] = (u8)c;
    }
    if (s_pos == 0) short_name[s_pos++] = '_';
    short_name[s_pos++] = '~';
    short_name[s_pos++] = '1';
    if (dot_idx != -1)
    {
        int e_pos = 8;
        for (int i = dot_idx + 1; i < name_len && e_pos < 11; i++)
        {
            char c = name[i];
            if (c == ' ') continue;
            if (c >= 'a' && c <= 'z') c -= 32;
            short_name[e_pos++] = (u8)c;
        }
    }

    struct fat32_dir_entry sfn_entry;
    memset(&sfn_entry, 0, sizeof(sfn_entry));
    for (int i = 0; i < 11; i++) sfn_entry.name_[i] = (char)short_name[i];
    sfn_entry.attr_ = (existing_cluster != 0) ? existing_attr : (is_dir ? FAT_ATTR_DIRECTORY : FAT_ATTR_ARCHIVE);
    sfn_entry.cluster_high_ = (u16)((cluster >> 16) & 0xFFFFU);
    sfn_entry.cluster_low_ = (u16)(cluster & 0xFFFFU);
    sfn_entry.file_size_ = (existing_cluster != 0) ? existing_size : 0;
    u8 chksum = fat32__lfn_checksum(short_name);
    int lfn_entries = (name_len + 12) / 13;
    if (lfn_entries < 1) lfn_entries = 1;
    if (lfn_entries > 20) lfn_entries = 20;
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
    u32 cluster_size = (u32)bpb__.sectors_per_cluster_ * bpb__.bytes_per_sector_;
    u8 *cluster_buf = (u8 *)malloc_kern(cluster_size);
    if (!cluster_buf) return 0;
    u32 current_cluster = parent_cluster;
    u32 prev_cluster = 0;
    while (1)
    {
        if (current_cluster >= 0x0FFFFFF8U || current_cluster < 2)
        {
            if (prev_cluster == 0) break;
            u32 ext_cluster = fat32__alloc_cluster();
            if (!ext_cluster) break;
            fat32__set_next_cluster(prev_cluster, ext_cluster);
            current_cluster = ext_cluster;
        }
        u32 lba = fat32__cluster_to_lba(current_cluster);
        blk__read_sects(cur_drive__, lba, bpb__.sectors_per_cluster_, cluster_buf, false);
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
                blk__write_sects(cur_drive__, lba, bpb__.sectors_per_cluster_, cluster_buf);
                if (init_dir_dots)
                {
                    memset(cluster_buf, 0, cluster_size);
                    struct fat32_dir_entry dot;
                    memset(&dot, 0, sizeof(dot));
                    dot.name_[0] = '.';
                    for (int k = 1; k < 11; k++) dot.name_[k] = ' ';
                    dot.attr_ = FAT_ATTR_DIRECTORY;
                    dot.cluster_high_ = (u16)((cluster >> 16) & 0xFFFFU);
                    dot.cluster_low_ = (u16)(cluster & 0xFFFFU);
                    memcpy(cluster_buf, &dot, 32);
                    struct fat32_dir_entry dotdot;
                    memset(&dotdot, 0, sizeof(dotdot));
                    dotdot.name_[0] = '.';
                    dotdot.name_[1] = '.';
                    for (int k = 2; k < 11; k++) dotdot.name_[k] = ' ';
                    dotdot.attr_ = FAT_ATTR_DIRECTORY;
                    u32 p_cluster = (parent_cluster == root_cluster__) ? 0 : parent_cluster;
                    dotdot.cluster_high_ = (u16)((p_cluster >> 16) & 0xFFFFU);
                    dotdot.cluster_low_ = (u16)(p_cluster & 0xFFFFU);
                    memcpy(cluster_buf + 32, &dotdot, 32);
                    u32 new_lba = fat32__cluster_to_lba(cluster);
                    blk__write_sects(cur_drive__, new_lba, bpb__.sectors_per_cluster_, cluster_buf);
                }
                mfree_kern(cluster_buf);
                return cluster;
            }
        }
        prev_cluster = current_cluster;
        current_cluster = fat32__fetch_next_cluster(current_cluster);
    }
    mfree_kern(cluster_buf);
    return 0;
}
static u32 fat32__create_entry(u32 parent_cluster, const char *name, bool is_dir)
{
    return fat32__create_entry_ext(parent_cluster, name, is_dir, 0, 0, 0, is_dir);
}
int fat32__rename(const char *old_path, const char *new_path)
{
    u32 old_size = 0;
    bool is_dir = false;
    u32 target_cluster = fat32__resolve_path(old_path, &old_size, &is_dir);
    if (target_cluster == 0) return -err_noent;
    if (target_cluster == root_cluster__) return -err_busy;
    char p_path[256];
    int i = 0;
    int last_slash = -1;
    while (old_path[i] && i < 255)
    {
        p_path[i] = old_path[i];
        if (old_path[i] == '/') last_slash = i;
        i++;
    }
    p_path[i] = '\0';
    u32 p_cluster_old = root_cluster__;
    if (last_slash != -1)
    {
        if (last_slash == 0) p_path[1] = '\0';
        else p_path[last_slash] = '\0';
        p_cluster_old = fat32__resolve_path(p_path, 0, 0);
    }
    if (p_cluster_old == 0) return -err_noent;
    char n_path[256];
    i = 0;
    int n_last_slash = -1;
    while (new_path[i] && i < 255)
    {
        n_path[i] = new_path[i];
        if (new_path[i] == '/') n_last_slash = i;
        i++;
    }
    n_path[i] = '\0';
    const char *new_filename = new_path;
    u32 p_cluster_new = root_cluster__;
    if (n_last_slash != -1)
    {
        new_filename = new_path + n_last_slash + 1;
        if (n_last_slash == 0) n_path[1] = '\0';
        else n_path[n_last_slash] = '\0';
        p_cluster_new = fat32__resolve_path(n_path, 0, 0);
    }
    if (p_cluster_new == 0 || new_filename[0] == '\0') return -err_noent;
    if (fat32__resolve_path(new_path, 0, 0) != 0) return -err_exist;
    u8 target_attr = is_dir ? FAT_ATTR_DIRECTORY : 0;
    u32 res = fat32__create_entry_ext(p_cluster_new, new_filename, is_dir, target_cluster, old_size, target_attr, false);
    if (res == 0)
        return -err_nospc;
    u32 cluster_size = (u32)bpb__.sectors_per_cluster_ * bpb__.bytes_per_sector_;
    u8 *cluster_buf = (u8 *)malloc_kern(cluster_size);
    if (!cluster_buf) return -err_nomem;
    u32 current_cluster = p_cluster_old;
    bool deleted = false;
    while (current_cluster < 0x0FFFFFF8U && !deleted)
    {
        u32 lba = fat32__cluster_to_lba(current_cluster);
        blk__read_sects(cur_drive__, lba, bpb__.sectors_per_cluster_, cluster_buf, false);

        for (int k = 0; k < bpb__.sectors_per_cluster_ * bpb__.bytes_per_sector_; k += 32)
        {
            struct fat32_dir_entry *entry = (struct fat32_dir_entry *)(cluster_buf + k);
            if (entry->name_[0] == 0x00) break;
            if ((u8)entry->name_[0] == 0xE5) continue;
            if (entry->attr_ == FAT_ATTR_LFN) continue;
            u32 c = ((u32)entry->cluster_high_ << 16) | entry->cluster_low_;
            if (c == target_cluster)
            {
                entry->name_[0] = (char)0xE5;
                int j = k - 32;
                while (j >= 0)
                {
                    struct fat32_dir_entry *prev = (struct fat32_dir_entry *)(cluster_buf + j);
                    if (prev->attr_ == FAT_ATTR_LFN) prev->name_[0] = (char)0xE5;
                    else break;
                    j -= 32;
                }
                blk__write_sects(cur_drive__, lba, bpb__.sectors_per_cluster_, cluster_buf);
                deleted = true;
                break;
            }
        }
        current_cluster = fat32__fetch_next_cluster(current_cluster);
    }
    if (!deleted)
    {
        mfree_kern(cluster_buf);
        return -err_noent;
    }
    if (is_dir)
    {
        u32 lba = fat32__cluster_to_lba(target_cluster);
        blk__read_sects(cur_drive__, lba, 1, cluster_buf, false);
        for (int k = 0; k < bpb__.bytes_per_sector_; k += 32)
        {
            struct fat32_dir_entry *entry = (struct fat32_dir_entry *)(cluster_buf + k);
            if (entry->name_[0] == '.' && entry->name_[1] == '.')
            {
                u32 p_cl = (p_cluster_new == root_cluster__) ? 0 : p_cluster_new;
                entry->cluster_high_ = (u16)((p_cl >> 16) & 0xFFFFU);
                entry->cluster_low_ = (u16)(p_cl & 0xFFFFU);
                blk__write_sects(cur_drive__, lba, 1, cluster_buf);
                break;
            }
        }
    }
    mfree_kern(cluster_buf);
    fat32__inval_cache();
    return 0;
}
static void fat32__update_file_sz(u32 p_cluster, u32 cluster, u32 new_size)
{
    if (cluster == 0) return;
    u32 cluster_size = (u32)bpb__.sectors_per_cluster_ * bpb__.bytes_per_sector_;
    u8 *cluster_buf = (u8 *)malloc_kern(cluster_size);
    if (!cluster_buf) return;
    u32 current_cluster = p_cluster;
    while (current_cluster < 0x0FFFFFF8U)
    {
        u32 lba = fat32__cluster_to_lba(current_cluster);
        blk__read_sects(cur_drive__, lba, bpb__.sectors_per_cluster_, cluster_buf, false);
        for (u32 i = 0; i < cluster_size; i += 32)
        {
            struct fat32_dir_entry *entry = (struct fat32_dir_entry *)(cluster_buf + i);
            if (entry->name_[0] == 0x00) break;
            if ((u8)entry->name_[0] == 0xE5) continue;
            if (entry->attr_ == FAT_ATTR_LFN) continue;

            u32 c = ((u32)entry->cluster_high_ << 16) | entry->cluster_low_;
            if (c == cluster)
            {
                entry->file_size_ = new_size;
                blk__write_sects(cur_drive__, lba, bpb__.sectors_per_cluster_, cluster_buf);
                mfree_kern(cluster_buf);
                return;
            }
        }
        current_cluster = fat32__fetch_next_cluster(current_cluster);
    }
    mfree_kern(cluster_buf);
}
static u32 fat32_cached_cl__ = 0xFFFFFFFFU;
static u8 *fat32_cached_buf__ = 0;
static int fat32__node_read(struct vfs_node *node, u64 off, u32 size, u8 *out_buf)
{
    irq_flags_t lflags;
    spin_lock_irqsave(&fat32_lock__, &lflags);
    if (off >= node->size_)
    {
        spin_unlock_irqrestore(&fat32_lock__, lflags);
        return 0;
    }
    if (off + size > node->size_) size = node->size_ - (u32)off;

    u32 cluster_size = (u32)bpb__.sectors_per_cluster_ * bpb__.bytes_per_sector_;
    if (!fat32_cached_buf__)
    {
        fat32_cached_buf__ = (u8 *)malloc_kern(cluster_size);
        if (!fat32_cached_buf__)
        {
            spin_unlock_irqrestore(&fat32_lock__, lflags);
            return -err_nomem;
        }
    }
    u32 start_cluster_idx = (u32)(off / cluster_size);
    u32 cluster_off = (u32)(off % cluster_size);
    u32 current_cluster = node->inode_;
    for (u32 i = 0; i < start_cluster_idx; i++)
    {
        current_cluster = fat32__fetch_next_cluster(current_cluster);
        if (current_cluster >= 0x0FFFFFF8U)
        {
            spin_unlock_irqrestore(&fat32_lock__, lflags);
            return 0;
        }
    }
    u32 bytes_read = 0;
    while (bytes_read < size)
    {
        u32 chunk = cluster_size - cluster_off;
        if (chunk > size - bytes_read) chunk = size - bytes_read;
        u32 current_lba = fat32__cluster_to_lba(current_cluster);
        if (current_cluster != fat32_cached_cl__)
        {
            u32 cur_cl_start = (u32)(off - cluster_off + bytes_read);
            u32 left_in_file = node->size_ > cur_cl_start ? node->size_ - cur_cl_start : 0;
            u32 secs_to_read = bpb__.sectors_per_cluster_;
            if (left_in_file < cluster_size) secs_to_read = (left_in_file + 511U) / 512U;
            if (secs_to_read == 0) secs_to_read = 1;
            blk__read_sects(cur_drive__, current_lba, (u8)secs_to_read, fat32_cached_buf__, false);
            fat32_cached_cl__ = current_cluster;
        }
        memcpy(out_buf + bytes_read, fat32_cached_buf__ + cluster_off, chunk);
        bytes_read += chunk;
        cluster_off = 0;
        if (bytes_read < size)
        {
            current_cluster = fat32__fetch_next_cluster(current_cluster);
            if (current_cluster >= 0x0FFFFFF8U) break;
        }
    }
    spin_unlock_irqrestore(&fat32_lock__, lflags);
    return (int)bytes_read;
}
static int fat32__node_write(struct vfs_node *node, u64 off, u32 size, const u8 *buf)
{
    if (size == 0) return 0;
    irq_flags_t lflags;
    spin_lock_irqsave(&fat32_lock__, &lflags);
    fat32_cached_cl__ = 0xFFFFFFFFU;
    fat32__inval_cache();
    u32 cluster_size = (u32)bpb__.sectors_per_cluster_ * bpb__.bytes_per_sector_;
    u32 current_cluster = node->inode_;
    u32 skip_clusters = (u32)(off / cluster_size);
    u32 cluster_off = (u32)(off % cluster_size);
    for (u32 i = 0; i < skip_clusters; i++)
    {
        u32 next = fat32__fetch_next_cluster(current_cluster);
        if (next >= 0x0FFFFFF8U || next <= 1)
        {
            next = fat32__alloc_cluster();
            if (!next)
            {
                spin_unlock_irqrestore(&fat32_lock__, lflags);
                return 0;
            }
            fat32__set_next_cluster(current_cluster, next);
        }
        current_cluster = next;
    }
    u8 *temp = (u8 *)malloc_kern(cluster_size);
    if (!temp)
    {
        spin_unlock_irqrestore(&fat32_lock__, lflags);
        return -err_nomem;
    }
    u32 bytes_written = 0;
    while (bytes_written < size)
    {
        u32 bytes_to_copy = cluster_size - cluster_off;
        if (bytes_to_copy > size - bytes_written) bytes_to_copy = size - bytes_written;
        u32 lba = fat32__cluster_to_lba(current_cluster);
        if (bytes_to_copy < cluster_size)
            blk__read_sects(cur_drive__, lba, bpb__.sectors_per_cluster_, temp, false);
        memcpy(temp + cluster_off, buf + bytes_written, bytes_to_copy);
        blk__write_sects(cur_drive__, lba, bpb__.sectors_per_cluster_, temp);
        bytes_written += bytes_to_copy;
        cluster_off = 0;
        if (bytes_written < size)
        {
            u32 next = fat32__fetch_next_cluster(current_cluster);
            if (next >= 0x0FFFFFF8U || next <= 1)
            {
                next = fat32__alloc_cluster();
                if (!next) break;
                fat32__set_next_cluster(current_cluster, next);
            }
            current_cluster = next;
        }
    }
    mfree_kern(temp);
    u32 new_size = (u32)(off + bytes_written);
    if (new_size > node->size_)
    {
        node->size_ = new_size;
        u32 p_cluster = (u32)(u64)node->ptr_;
        if (p_cluster == 0) p_cluster = root_cluster__;
        fat32__update_file_sz(p_cluster, node->inode_, new_size);
    }
    spin_unlock_irqrestore(&fat32_lock__, lflags);
    return (int)bytes_written;
}
static void fat32__node_close(struct vfs_node *node)
{
    if (!node) return;
    if (node->flags_ & (O_WRONLY | O_RDWR | O_CREAT | O_TRUNC))
    {
        irq_flags_t lflags;
        spin_lock_irqsave(&fat32_lock__, &lflags);
        u32 p_cluster = (u32)(u64)node->ptr_;
        if (p_cluster == 0) p_cluster = root_cluster__;
        fat32__update_file_sz(p_cluster, node->inode_, node->size_);
        fat32__inval_cache();
        spin_unlock_irqrestore(&fat32_lock__, lflags);
    }
}
int fat32__open_node(const char *path, int flags, struct vfs_node **out_node)
{
    u32 file_size = 0;
    bool is_dir = false;
    u32 start_cluster = fat32__resolve_path(path, &file_size, &is_dir);
    char p_path[256];
    int i = 0;
    int last_slash = -1;
    while (path[i] && i < 255)
    {
        p_path[i] = path[i];
        if (path[i] == '/') last_slash = i;
        i++;
    }
    p_path[i] = '\0';
    const char *filename = path;
    u32 p_cluster = root_cluster__;
    if (last_slash != -1)
    {
        filename = path + last_slash + 1;
        if (last_slash == 0) p_path[1] = '\0';
        else p_path[last_slash] = '\0';
        p_cluster = fat32__resolve_path(p_path, 0, 0);
    }
    if (start_cluster == 0)
    {
        if (flags & O_CREAT)
        {
            if (p_cluster == 0) return -err_noent;

            start_cluster = fat32__create_entry(p_cluster, filename, false);
            if (start_cluster == 0) return -err_nospc;
            file_size = 0;
            fat32__inval_cache();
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
        if (is_dir) return -err_isdir;
        if (flags & O_TRUNC)
        {
            u32 next = fat32__fetch_next_cluster(start_cluster);
            fat32__set_next_cluster(start_cluster, 0x0FFFFFFFU);
            u32 current = next;
            while (current >= 2 && current < 0x0FFFFFF8U)
            {
                u32 n = fat32__fetch_next_cluster(current);
                fat32__set_next_cluster(current, 0);
                current = n;
            }
            file_size = 0;
            fat32__update_file_sz(p_cluster, start_cluster, 0);
            fat32__inval_cache();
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
    struct vfs_node *node = (struct vfs_node *)malloc_kern(sizeof(struct vfs_node));
    if (!node) return -err_nomem;
    memset(node, 0, sizeof(struct vfs_node));
    strcpy(node->name_, token);
    node->flags_ = (u32)flags;
    node->size_ = file_size;
    node->inode_ = start_cluster;
    node->position_ = 0;
    node->refcount_ = 1;
    node->read_ = fat32__node_read;
    node->write_ = fat32__node_write;
    node->close_ = fat32__node_close;
    node->ptr_ = (void *)(u64)p_cluster;
    *out_node = node;
    return 0;
}
int fat32__mkdir(const char *path)
{
    char p_path[256];
    int i = 0;
    int last_slash = -1;
    while (path[i] && i < 255)
    {
        p_path[i] = path[i];
        if (path[i] == '/') last_slash = i;
        i++;
    }
    p_path[i] = '\0';
    const char *filename = path;
    u32 p_cluster = root_cluster__;
    if (last_slash != -1)
    {
        filename = path + last_slash + 1;
        if (last_slash == 0) p_path[1] = '\0';
        else p_path[last_slash] = '\0';
        p_cluster = fat32__resolve_path(p_path, 0, 0);
    }
    if (p_cluster == 0) return -err_noent;
    u32 dummy_size = 0;
    bool dummy_dir = false;
    if (fat32__resolve_path(path, &dummy_size, &dummy_dir) != 0) return -err_exist;
    u32 cluster = fat32__create_entry(p_cluster, filename, true);
    if (cluster == 0) return -err_nospc;
    fat32__inval_cache();
    return 0;
}
static bool is_fat32_dir_empty(u32 dir_cluster)
{
    if (dir_cluster < 2) return false;
    u8 *sector_buf = (u8 *)malloc_kern(512);
    if (!sector_buf) return false;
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
                    return true;
                }
                if ((u8)entry->name_[0] == 0xE5) continue;
                if (entry->attr_ & FAT_ATTR_VOLUME_ID) continue;
                if (entry->attr_ == FAT_ATTR_LFN) continue;
                if (entry->name_[0] == '.' &&
                    (entry->name_[1] == ' ' || (entry->name_[1] == '.' && entry->name_[2] == ' ')))
                    continue;
                mfree_kern(sector_buf);
                return false;
            }
        }
        current_cluster = fat32__fetch_next_cluster(current_cluster);
    }
    mfree_kern(sector_buf);
    return true;
}
int fat32__unlink(const char *path)
{
    u32 file_size = 0;
    bool is_dir = false;
    u32 target_cluster = fat32__resolve_path(path, &file_size, &is_dir);
    if (target_cluster == 0) return -err_noent;
    if (target_cluster == root_cluster__) return -err_busy;
    if (is_dir && !is_fat32_dir_empty(target_cluster)) return -err_notempty;
    char p_path[256];
    int i = 0;
    int last_slash = -1;
    while (path[i] && i < 255)
    {
        p_path[i] = path[i];
        if (path[i] == '/') last_slash = i;
        i++;
    }
    p_path[i] = '\0';
    u32 p_cluster = root_cluster__;
    if (last_slash != -1)
    {
        if (last_slash == 0) p_path[1] = '\0';
        else p_path[last_slash] = '\0';
        p_cluster = fat32__resolve_path(p_path, 0, 0);
    }
    if (p_cluster == 0) return -err_noent;
    u32 cluster_size = (u32)bpb__.sectors_per_cluster_ * bpb__.bytes_per_sector_;
    u8 *cluster_buf = (u8 *)malloc_kern(cluster_size);
    if (!cluster_buf) return -err_nomem;
    u32 current_cluster = p_cluster;
    bool deleted = false;
    while (current_cluster < 0x0FFFFFF8U && !deleted)
    {
        u32 lba = fat32__cluster_to_lba(current_cluster);
        blk__read_sects(cur_drive__, lba, bpb__.sectors_per_cluster_, cluster_buf, false);
        for (int k = 0; k < bpb__.sectors_per_cluster_ * bpb__.bytes_per_sector_; k += 32)
        {
            struct fat32_dir_entry *entry = (struct fat32_dir_entry *)(cluster_buf + k);
            if (entry->name_[0] == 0x00) break;
            if ((u8)entry->name_[0] == 0xE5) continue;
            if (entry->attr_ == FAT_ATTR_LFN) continue;
            u32 c = ((u32)entry->cluster_high_ << 16) | entry->cluster_low_;
            if (c == target_cluster)
            {
                entry->name_[0] = (char)0xE5;
                int j = k - 32;
                while (j >= 0)
                {
                    struct fat32_dir_entry *prev = (struct fat32_dir_entry *)(cluster_buf + j);
                    if (prev->attr_ == FAT_ATTR_LFN) prev->name_[0] = (char)0xE5;
                    else break;
                    j -= 32;
                }
                blk__write_sects(cur_drive__, lba, bpb__.sectors_per_cluster_, cluster_buf);
                deleted = true;
                break;
            }
        }
        current_cluster = fat32__fetch_next_cluster(current_cluster);
    }
    mfree_kern(cluster_buf);
    if (!deleted) return -err_noent;
    current_cluster = target_cluster;
    while (current_cluster >= 2 && current_cluster < 0x0FFFFFF8U)
    {
        u32 next = fat32__fetch_next_cluster(current_cluster);
        fat32__set_next_cluster(current_cluster, 0);
        current_cluster = next;
    }
    fat32__inval_cache();
    return 0;
}
static int fat32__vfs_mount(int drive, struct vfs_mount *mount)
{
    (void)mount;
    irq_flags_t lflags;
    spin_lock_irqsave(&fat32_lock__, &lflags);
    int res = fat32__init(drive);
    spin_unlock_irqrestore(&fat32_lock__, lflags);
    return res;
}
static int fat32__vfs_open_node(struct vfs_mount *mount, const char *path, int flags, struct vfs_node **out_node)
{
    (void)mount;
    irq_flags_t lflags;
    spin_lock_irqsave(&fat32_lock__, &lflags);
    int res = fat32__open_node(path, flags, out_node);
    spin_unlock_irqrestore(&fat32_lock__, lflags);
    return res;
}
static int fat32__vfs_readdir(struct vfs_mount *mount, const char *path, struct vfs_dirent *entries, int max_entries)
{
    (void)mount;
    if (!entries || max_entries <= 0)
        return -err_inval;
    if (max_entries > 4096)
        max_entries = 4096;
    struct fat32_dirent_info *fat_entries =
        (struct fat32_dirent_info *)malloc_kern((usize)max_entries * sizeof(struct fat32_dirent_info));
    if (!fat_entries) return -err_nomem;
    irq_flags_t lflags;
    spin_lock_irqsave(&fat32_lock__, &lflags);
    int count = fat32__list_dir(path, fat_entries, max_entries);
    spin_unlock_irqrestore(&fat32_lock__, lflags);
    if (count > 0)
    {
        for (int i = 0; i < count; i++)
        {
            int k = 0;
            while (fat_entries[i].name_[k] && k < 63)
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
static int fat32__vfs_mkdir(struct vfs_mount *mount, const char *path)
{
    (void)mount;
    irq_flags_t lflags;
    spin_lock_irqsave(&fat32_lock__, &lflags);
    int res = fat32__mkdir(path);
    spin_unlock_irqrestore(&fat32_lock__, lflags);
    return res;
}
static int fat32__vfs_unlink(struct vfs_mount *mount, const char *path)
{
    (void)mount;
    irq_flags_t lflags;
    spin_lock_irqsave(&fat32_lock__, &lflags);
    int res = fat32__unlink(path);
    spin_unlock_irqrestore(&fat32_lock__, lflags);
    return res;
}
static int fat32__vfs_rename(struct vfs_mount *mount, const char *old_path, const char *new_path)
{
    (void)mount;
    irq_flags_t lflags;
    spin_lock_irqsave(&fat32_lock__, &lflags);
    int res = fat32__rename(old_path, new_path);
    spin_unlock_irqrestore(&fat32_lock__, lflags);
    return res;
}
static int fat32__vfs_stat(struct vfs_mount *mount, const char *path, struct stat *out_st)
{
    (void)mount;
    if (!out_st) return -err_inval;
    irq_flags_t lflags;
    spin_lock_irqsave(&fat32_lock__, &lflags);
    u32 size = 0;
    bool is_dir = false;
    u32 cluster = fat32__resolve_path(path, &size, &is_dir);
    spin_unlock_irqrestore(&fat32_lock__, lflags);
    if (cluster == 0 && (path[0] != '/' || path[1] != '\0')) return -err_noent;
    if (cluster == 0) is_dir = true;
    out_st->size_ = size;
    out_st->is_dir_ = is_dir ? 1 : 0;
    out_st->mode_ = is_dir ? (0040000U | 0755U) : (0100000U | 0644U);
    out_st->uid_ = 0;
    out_st->gid_ = 0;
    out_st->mtime_ = 0;
    return 0;
}
struct vfs_fs_ops fat32_fs_ops__ =
{
    .name_ = "fat32",
    .mount_ = fat32__vfs_mount,
    .open_node_ = fat32__vfs_open_node,
    .readdir_ = fat32__vfs_readdir,
    .mkdir_ = fat32__vfs_mkdir,
    .unlink_ = fat32__vfs_unlink,
    .rename_ = fat32__vfs_rename,
    .stat_ = fat32__vfs_stat
};

// end