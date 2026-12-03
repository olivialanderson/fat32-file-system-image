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
void to_short_name(const char *name, uint8_t out[11])
{
    memset(out, ' ', 11);

    if (strcmp(name, ".") == 0 || strcmp(name, "..") == 0) {
        memcpy(out, name, strlen(name));
        return;
    }

    for (int i = 0; i < 11 && name[i] != '\0'; i++)
        out[i] = (uint8_t)toupper((unsigned char)name[i]);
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

    if (strlen(name) > 11)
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
void set_fat_entry(FileSystem *fs, uint32_t cluster, uint32_t value)
{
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
int add_dir_entry(FileSystem *fs, uint32_t dir_cluster, const DirEntry *entry)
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
                fwrite(entry, sizeof(DirEntry), 1, fs->fp);
                fflush(fs->fp);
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
    fwrite(entry, sizeof(DirEntry), 1, fs->fp);
    fflush(fs->fp);
    return 0;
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
