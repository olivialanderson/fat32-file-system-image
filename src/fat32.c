#include "fat32.h"

#include <ctype.h>
#include <string.h>

/* Opens the image, reads the boot sector, and sets the cwd to root.
 * Returns 0 on success, -1 on failure. */
int mount_image(FileSystem *fs, const char *path)
{
    memset(fs, 0, sizeof(*fs));

    fs->fp = fopen(path, "r+b");
    if (fs->fp == NULL) {
        fprintf(stderr, "Error: could not open image file '%s'\n", path);
        return -1;
    }

    if (fread(&fs->bs, sizeof(BootSector), 1, fs->fp) != 1) {
        fprintf(stderr, "Error: could not read boot sector\n");
        fclose(fs->fp);
        return -1;
    }

    /* Prompt shows just the file name, not the full path. */
    const char *name = strrchr(path, '/');
    name = (name != NULL) ? name + 1 : path;
    snprintf(fs->image_name, sizeof(fs->image_name), "%s", name);

    fs->first_data_sector = fs->bs.BPB_RsvdSecCnt +
                            fs->bs.BPB_NumFATs * fs->bs.BPB_FATSz32;
    fs->cwd_cluster = fs->bs.BPB_RootClus;
    strcpy(fs->cwd_path, "/");
    init_open_file_table(fs);
    return 0;
}

void unmount_image(FileSystem *fs)
{
    if (fs->fp != NULL) {
        fclose(fs->fp);
        fs->fp = NULL;
    }
}

/* Byte offset in the image where a given data cluster starts. */
uint32_t cluster_to_offset(const FileSystem *fs, uint32_t cluster)
{
    uint32_t sector = fs->first_data_sector +
                      (cluster - 2) * fs->bs.BPB_SecPerClus;
    return sector * fs->bs.BPB_BytsPerSec;
}

/* Reads the FAT entry for a cluster (the next cluster in its chain).
 * A value >= 0x0FFFFFF8 means end of chain. */
uint32_t get_fat_entry(const FileSystem *fs, uint32_t cluster)
{
    uint32_t offset = fs->bs.BPB_RsvdSecCnt * fs->bs.BPB_BytsPerSec +
                      cluster * 4;
    uint32_t entry = 0;

    fseek(fs->fp, offset, SEEK_SET);
    fread(&entry, sizeof(entry), 1, fs->fp);
    return entry & 0x0FFFFFFF;
}

/* First data cluster of an entry, built from its high and low halves. */
uint32_t entry_cluster(const DirEntry *entry)
{
    return ((uint32_t)entry->DIR_FstClusHI << 16) | entry->DIR_FstClusLO;
}

/* Converts a name like "dir1" into the 11-byte, space-padded, uppercase
 * form stored on disk ("DIR1       "). "." and ".." are kept as-is. */
int valid_short_name(const char *name)
{
    if (!name || !*name)
        return 0;

    const char *dot = strchr(name, '.');
    size_t base = dot ? (size_t)(dot - name) : strlen(name);
    size_t ext = dot ? strlen(dot + 1) : 0;

    if (base == 0 || base > 8 || ext > 3)
        return 0;

    if (dot && (ext == 0 || strchr(dot + 1, '.')))
        return 0;

    for (const unsigned char *p =
             (const unsigned char *)name; *p; p++) {
        if (*p <= 32 || *p >= 127 ||
            strchr("\"*+,/:;<=>?[\\]|", *p))
            return 0;
    }

    return 1;
}

void to_short_name(const char *name, uint8_t out[11])
{
    memset(out, ' ', 11);

    if (strcmp(name, ".") == 0 || strcmp(name, "..") == 0) {
        memcpy(out, name, strlen(name));
        return;
    }

    if (!valid_short_name(name))
        return;

    const char *dot = strchr(name, '.');
    size_t base = dot ? (size_t)(dot - name) : strlen(name);

    for (size_t i = 0; i < base; i++)
        out[i] = (uint8_t)toupper((unsigned char)name[i]);

    if (dot) {
        for (size_t i = 0; dot[i + 1]; i++)
            out[8 + i] =
                (uint8_t)toupper((unsigned char)dot[i + 1]);
    }
}

/* Searches a directory for an entry with the given name. Skips deleted,
 * long-name, and volume label entries. On success, copies the entry into
 * *out, stores its byte offset in *offset_out (if not NULL), and returns 0.
 * Returns -1 if no entry has that name. */
int find_entry(FileSystem *fs, uint32_t dir_cluster, const char *name,
               DirEntry *out, uint32_t *offset_out)
{
    uint8_t target[11];
    uint32_t cluster_size = fs->bs.BPB_BytsPerSec * fs->bs.BPB_SecPerClus;
    uint32_t entries_per_cluster = cluster_size / sizeof(DirEntry);
    uint32_t cluster = dir_cluster;

    if (strcmp(name, ".") != 0 &&
        strcmp(name, "..") != 0 &&
        !valid_short_name(name))
        return -1;
    to_short_name(name, target);

    while (cluster >= 2 && cluster < END_OF_CHAIN) {
        uint32_t base = cluster_to_offset(fs, cluster);

        for (uint32_t i = 0; i < entries_per_cluster; i++) {
            DirEntry entry;
            uint32_t offset = base + i * sizeof(DirEntry);

            fseek(fs->fp, offset, SEEK_SET);
            fread(&entry, sizeof(DirEntry), 1, fs->fp);

            if (entry.DIR_Name[0] == ENTRY_END)
                return -1;
            if (entry.DIR_Name[0] == ENTRY_DELETED)
                continue;
            if ((entry.DIR_Attr & ATTR_LONG_NAME) == ATTR_LONG_NAME)
                continue;
            if (entry.DIR_Attr & ATTR_VOLUME_ID)
                continue;

            if (memcmp(entry.DIR_Name, target, 11) == 0) {
                *out = entry;
                if (offset_out != NULL)
                    *offset_out = offset;
                return 0;
            }
        }
        cluster = get_fat_entry(fs, cluster);
    }
    return -1;
}

/* Writes a FAT entry in every FAT copy so they stay in sync.
 * The top 4 bits of each entry are reserved, so they are preserved. */
static void update_fsinfo(FileSystem *fs, int change)
{
    uint16_t info = 0, backup = 0;

    if (fseek(fs->fp, 48, SEEK_SET) != 0 ||
        fread(&info, 2, 1, fs->fp) != 1 ||
        fread(&backup, 2, 1, fs->fp) != 1)
        return;

    if (info == 0 || info >= fs->bs.BPB_RsvdSecCnt)
        return;

    uint32_t sectors[2] = {info, (uint32_t)backup + info};

    for (int i = 0; i < 2; i++) {
        if (i == 1 &&
            (backup == 0 || backup == 0xFFFF ||
             sectors[i] >= fs->bs.BPB_RsvdSecCnt))
            continue;

        long base = (long)sectors[i] * fs->bs.BPB_BytsPerSec;
        uint32_t lead, structure, trail, count;
        uint32_t unknown = 0xFFFFFFFF;

        if (fseek(fs->fp, base, SEEK_SET) != 0 ||
            fread(&lead, 4, 1, fs->fp) != 1 ||
            fseek(fs->fp, base + 484, SEEK_SET) != 0 ||
            fread(&structure, 4, 1, fs->fp) != 1 ||
            fread(&count, 4, 1, fs->fp) != 1 ||
            fseek(fs->fp, base + 508, SEEK_SET) != 0 ||
            fread(&trail, 4, 1, fs->fp) != 1)
            continue;

        if (lead != 0x41615252 ||
            structure != 0x61417272 ||
            trail != 0xAA550000)
            continue;

        uint32_t total =
            (fs->bs.BPB_TotSec32 - fs->first_data_sector) /
            fs->bs.BPB_SecPerClus;

        if (count != unknown) {
            if (count > total ||
                (change < 0 && count == 0) ||
                (change > 0 && count == total))
                count = unknown;
            else if (change < 0)
                count--;
            else
                count++;
        }

        if (fseek(fs->fp, base + 488, SEEK_SET) == 0) {
            fwrite(&count, 4, 1, fs->fp);
            fwrite(&unknown, 4, 1, fs->fp);
        }
    }

    fflush(fs->fp);
}

void set_fat_entry(FileSystem *fs, uint32_t cluster, uint32_t value)
{
    uint32_t previous = get_fat_entry(fs, cluster);
    uint32_t fat_bytes = fs->bs.BPB_FATSz32 * fs->bs.BPB_BytsPerSec;
    uint32_t first_fat = fs->bs.BPB_RsvdSecCnt * fs->bs.BPB_BytsPerSec;

    for (uint32_t i = 0; i < fs->bs.BPB_NumFATs; i++) {
        uint32_t offset = first_fat + i * fat_bytes + cluster * 4;
        uint32_t old = 0;

        fseek(fs->fp, offset, SEEK_SET);
        fread(&old, sizeof(old), 1, fs->fp);

        uint32_t updated = (old & 0xF0000000) | (value & 0x0FFFFFFF);
        fseek(fs->fp, offset, SEEK_SET);
        fwrite(&updated, sizeof(updated), 1, fs->fp);
    }
    fflush(fs->fp);

    if (previous == 0 && (value & 0x0FFFFFFF) != 0)
        update_fsinfo(fs, -1);
    else if (previous != 0 && (value & 0x0FFFFFFF) == 0)
        update_fsinfo(fs, 1);
}

/* Finds a free cluster, marks it as the end of a chain, and fills it
 * with zeros. Returns the cluster number, or 0 if the disk is full. */
uint32_t alloc_cluster(FileSystem *fs)
{
    uint32_t data_sectors = fs->bs.BPB_TotSec32 - fs->first_data_sector;
    uint32_t last_cluster = data_sectors / fs->bs.BPB_SecPerClus + 1;
    uint32_t cluster_size = fs->bs.BPB_BytsPerSec * fs->bs.BPB_SecPerClus;

    for (uint32_t cluster = 2; cluster <= last_cluster; cluster++) {
        if (get_fat_entry(fs, cluster) != 0)
            continue;

        set_fat_entry(fs, cluster, EOC_MARK);

        uint8_t zero = 0;
        fseek(fs->fp, cluster_to_offset(fs, cluster), SEEK_SET);
        for (uint32_t i = 0; i < cluster_size; i++)
            fwrite(&zero, 1, 1, fs->fp);
        fflush(fs->fp);
        return cluster;
    }
    return 0;
}

/* Writes a new entry into the first free slot of a directory. If every
 * slot is used, the directory gets a new cluster added to its chain.
 * Returns 0 on success, -1 if the disk is full. */
int add_dir_entry_at(FileSystem *fs, uint32_t dir_cluster,
                     const DirEntry *entry, uint32_t *offset_out)
{
    uint32_t cluster_size = fs->bs.BPB_BytsPerSec * fs->bs.BPB_SecPerClus;
    uint32_t entries_per_cluster = cluster_size / sizeof(DirEntry);
    uint32_t cluster = dir_cluster;
    uint32_t last = dir_cluster;

    while (cluster >= 2 && cluster < END_OF_CHAIN) {
        uint32_t base = cluster_to_offset(fs, cluster);

        for (uint32_t i = 0; i < entries_per_cluster; i++) {
            uint32_t offset = base + i * sizeof(DirEntry);
            uint8_t first = 0;

            fseek(fs->fp, offset, SEEK_SET);
            fread(&first, 1, 1, fs->fp);

            if (first == ENTRY_END || first == ENTRY_DELETED) {
                fseek(fs->fp, offset, SEEK_SET);
                if (fwrite(entry, sizeof(DirEntry), 1, fs->fp) != 1 ||
                    fflush(fs->fp) != 0)
                    return -1;

                if (offset_out)
                    *offset_out = offset;
                return 0;
            }
        }
        last = cluster;
        cluster = get_fat_entry(fs, cluster);
    }

    /* Directory is full: extend it by one cluster. */
    uint32_t new_cluster = alloc_cluster(fs);
    if (new_cluster == 0)
        return -1;
    set_fat_entry(fs, last, new_cluster);

    fseek(fs->fp, cluster_to_offset(fs, new_cluster), SEEK_SET);
    if (fwrite(entry, sizeof(DirEntry), 1, fs->fp) != 1 ||
        fflush(fs->fp) != 0)
        return -1;

    if (offset_out)
        *offset_out = cluster_to_offset(fs, new_cluster);

    return 0;
}

int add_dir_entry(FileSystem *fs, uint32_t dir_cluster,
                  const DirEntry *entry)
{
    return add_dir_entry_at(fs, dir_cluster, entry, NULL);
}

/* Frees every cluster in a chain in every FAT copy. The complete chain is
 * validated before any FAT entry is changed. Returns 0 on success, -1 for an
 * invalid or cyclic chain. */
int free_cluster_chain(FileSystem *fs, uint32_t first_cluster)
{
    uint32_t data_sectors = fs->bs.BPB_TotSec32 - fs->first_data_sector;
    uint32_t last_cluster = data_sectors / fs->bs.BPB_SecPerClus + 1;
    uint32_t slow;
    uint32_t fast;

    if (first_cluster == 0)
        return 0;
    if (first_cluster < 2 || first_cluster > last_cluster) {
        printf("Error: invalid FAT cluster chain\n");
        return -1;
    }

    slow = first_cluster;
    fast = first_cluster;

    while (slow >= 2 && slow < END_OF_CHAIN &&
           slow <= last_cluster) {
        uint32_t next_slow = get_fat_entry(fs, slow);

        if (next_slow >= END_OF_CHAIN)
            break;
        if (next_slow < 2 || next_slow > last_cluster ||
            next_slow == 0x0FFFFFF7) {
            printf("Error: invalid FAT cluster chain\n");
            return -1;
        }

        slow = next_slow;

        for (int step = 0; step < 2; step++) {
            if (fast >= 2 && fast < END_OF_CHAIN &&
                fast <= last_cluster) {
                fast = get_fat_entry(fs, fast);
                if (fast >= END_OF_CHAIN)
                    break;
                if (fast < 2 || fast > last_cluster ||
                    fast == 0x0FFFFFF7) {
                    printf("Error: invalid FAT cluster chain\n");
                    return -1;
                }
            } else {
                break;
            }
        }

        if (slow == fast && slow >= 2) {
            printf("Error: cyclic FAT cluster chain\n");
            return -1;
        }
    }

    uint32_t cluster = first_cluster;
    while (cluster >= 2 && cluster < END_OF_CHAIN) {
        uint32_t next = get_fat_entry(fs, cluster);
        set_fat_entry(fs, cluster, 0);
        cluster = next;
    }
    fflush(fs->fp);
    return 0;
}

/* Initializes the shared open-file table. Gannon's open command should
 * allocate with find_open_file_slot(), set active and the fields below, and
 * set active = 0 when closing. */
void init_open_file_table(FileSystem *fs)
{
    memset(fs->open_files, 0, sizeof(fs->open_files));
}

OpenFileEntry *find_open_file_slot(FileSystem *fs)
{
    for (uint32_t i = 0; i < OPEN_FILE_TABLE_SIZE; i++) {
        if (!fs->open_files[i].active)
            return &fs->open_files[i];
    }
    return NULL;
}

OpenFileEntry *find_open_file_by_name(FileSystem *fs, const char *name)
{
    for (uint32_t i = 0; i < OPEN_FILE_TABLE_SIZE; i++) {
        if (fs->open_files[i].active &&
            strcmp(fs->open_files[i].name, name) == 0)
            return &fs->open_files[i];
    }
    return NULL;
}

OpenFileEntry *find_open_file_by_path(FileSystem *fs, const char *path)
{
    for (uint32_t i = 0; i < OPEN_FILE_TABLE_SIZE; i++) {
        if (fs->open_files[i].active &&
            strcmp(fs->open_files[i].path, path) == 0)
            return &fs->open_files[i];
    }
    return NULL;
}

int open_file_is_open(const FileSystem *fs, const char *path)
{
    for (uint32_t i = 0; i < OPEN_FILE_TABLE_SIZE; i++) {
        if (fs->open_files[i].active &&
            strcmp(fs->open_files[i].path, path) == 0)
            return 1;
    }
    return 0;
}

int open_file_is_open_in_directory(const FileSystem *fs,
                                   const char *directory_path)
{
    char prefix[512];

    if (strcmp(directory_path, "/") == 0) {
        prefix[0] = '/';
        prefix[1] = '\0';
    } else {
        snprintf(prefix, sizeof(prefix), "%s/", directory_path);
    }

    for (uint32_t i = 0; i < OPEN_FILE_TABLE_SIZE; i++) {
        const OpenFileEntry *entry = &fs->open_files[i];
        if (!entry->active)
            continue;
        if (strcmp(entry->path, directory_path) == 0 ||
            strncmp(entry->path, prefix, strlen(prefix)) == 0)
            return 1;
    }
    return 0;
}

void cmd_info(const FileSystem *fs)
{
    const BootSector *bs = &fs->bs;
    uint32_t data_sectors = bs->BPB_TotSec32 - fs->first_data_sector;
    uint32_t total_clusters = data_sectors / bs->BPB_SecPerClus;
    uint32_t fat_entries = bs->BPB_FATSz32 * bs->BPB_BytsPerSec / 4;
    uint64_t image_size = (uint64_t)bs->BPB_TotSec32 * bs->BPB_BytsPerSec;

    printf("Root cluster: %u\n", bs->BPB_RootClus);
    printf("Bytes per sector: %u\n", bs->BPB_BytsPerSec);
    printf("Sectors per cluster: %u\n", bs->BPB_SecPerClus);
    printf("Total clusters in data region: %u\n", total_clusters);
    printf("Entries in one FAT: %u\n", fat_entries);
    printf("Size of image (bytes): %llu\n", (unsigned long long)image_size);
}


int remove_lfn_entries(FileSystem *fs, uint32_t dir_cluster,
                       uint32_t entry_offset)
{
    uint32_t pending[20];
    unsigned int count = 0;
    uint32_t cluster = dir_cluster;
    uint32_t cluster_size =
        fs->bs.BPB_BytsPerSec * fs->bs.BPB_SecPerClus;

    if (cluster_size == 0 ||
        fs->bs.BPB_TotSec32 <= fs->first_data_sector)
        return -1;

    uint32_t limit =
        (fs->bs.BPB_TotSec32 - fs->first_data_sector) /
        fs->bs.BPB_SecPerClus + 1;

    uint32_t visited = 0;

    while (cluster >= 2 && cluster <= limit &&
           cluster < 0x0FFFFFF0 && ++visited <= limit) {
        uint32_t base = cluster_to_offset(fs, cluster);

        for (uint32_t i = 0;
             i < cluster_size / sizeof(DirEntry); i++) {
            uint32_t offset = base + i * sizeof(DirEntry);
            DirEntry entry;

            if (fseek(fs->fp, offset, SEEK_SET) != 0 ||
                fread(&entry, sizeof(entry), 1, fs->fp) != 1)
                return -1;

            if (offset == entry_offset) {
                uint8_t deleted = ENTRY_DELETED;

                for (unsigned int j = 0; j < count; j++) {
                    if (fseek(fs->fp, pending[j], SEEK_SET) != 0 ||
                        fwrite(&deleted, 1, 1, fs->fp) != 1)
                        return -1;
                }

                return fflush(fs->fp) == 0 ? 0 : -1;
            }

            if (entry.DIR_Name[0] == ENTRY_END)
                return -1;

            if (entry.DIR_Name[0] == ENTRY_DELETED) {
                count = 0;
            } else if (entry.DIR_Attr == ATTR_LONG_NAME) {
                if (count >= 20)
                    return -1;
                pending[count++] = offset;
            } else {
                count = 0;
            }
        }

        cluster = get_fat_entry(fs, cluster);
    }

    return -1;
}
