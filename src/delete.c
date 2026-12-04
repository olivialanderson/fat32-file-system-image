#include "delete.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>

static int valid_delete_name(const char *name)
{
    if (!valid_short_name(name)) {
        printf("Error: invalid FAT32 name\n");
        return 0;
    }
    return 1;
}

static int format_entry_name(const DirEntry *entry, char name[13])
{
    int len = 0;

    for (int i = 0; i < 8 && entry->DIR_Name[i] != ' '; i++)
        name[len++] = (char)toupper((unsigned char)entry->DIR_Name[i]);

    if (entry->DIR_Name[8] != ' ') {
        name[len++] = '.';
        for (int i = 8; i < 11 && entry->DIR_Name[i] != ' '; i++)
            name[len++] =
                (char)toupper((unsigned char)entry->DIR_Name[i]);
    }
    name[len] = '\0';
    return len;
}

static int build_canonical_path(const FileSystem *fs,
                                const DirEntry *entry, char path[512])
{
    char name[13];
    size_t needed;

    format_entry_name(entry, name);
    needed = strlen(fs->cwd_path) + strlen(name) + 1;
    if (needed > 512)
        return -1;

    strcpy(path, fs->cwd_path);
    strcat(path, name);
    return 0;
}

static void mark_entry_deleted(FileSystem *fs, uint32_t offset)
{
    uint8_t deleted = ENTRY_DELETED;
    fseek(fs->fp, offset, SEEK_SET);
    fwrite(&deleted, 1, 1, fs->fp);
    fflush(fs->fp);
}

static int directory_is_empty(FileSystem *fs, uint32_t dir_cluster)
{
    uint8_t dot[11];
    uint8_t dotdot[11];
    uint32_t cluster_size =
        fs->bs.BPB_BytsPerSec * fs->bs.BPB_SecPerClus;
    uint32_t entries_per_cluster = cluster_size / sizeof(DirEntry);

    to_short_name(".", dot);
    to_short_name("..", dotdot);

    uint32_t cluster = dir_cluster;
    while (cluster >= 2 && cluster < END_OF_CHAIN) {
        uint32_t base = cluster_to_offset(fs, cluster);

        for (uint32_t i = 0; i < entries_per_cluster; i++) {
            DirEntry entry;
            fseek(fs->fp, base + i * sizeof(DirEntry), SEEK_SET);
            fread(&entry, sizeof(DirEntry), 1, fs->fp);

            if (entry.DIR_Name[0] == ENTRY_END)
                return 1;
            if (entry.DIR_Name[0] == ENTRY_DELETED)
                continue;
            if ((entry.DIR_Attr & ATTR_LONG_NAME) == ATTR_LONG_NAME)
                continue;
            if (entry.DIR_Attr & ATTR_VOLUME_ID)
                continue;
            if (memcmp(entry.DIR_Name, dot, 11) == 0 ||
                memcmp(entry.DIR_Name, dotdot, 11) == 0)
                continue;
            return 0;
        }
        cluster = get_fat_entry(fs, cluster);
    }
    return 1;
}

void cmd_rm(FileSystem *fs, const char *filename)
{
    if (!valid_delete_name(filename))
        return;

    DirEntry entry;
    uint32_t entry_offset = 0;
    if (find_entry(fs, fs->cwd_cluster, filename, &entry, &entry_offset) != 0) {
        printf("Error: '%s' does not exist\n", filename);
        return;
    }
    if (entry.DIR_Attr & ATTR_DIRECTORY) {
        printf("Error: '%s' is a directory\n", filename);
        return;
    }

    char path[512];
    if (build_canonical_path(fs, &entry, path) != 0) {
        printf("Error: path too long\n");
        return;
    }
    if (open_file_is_open(fs, path)) {
        printf("Error: '%s' is open\n", filename);
        return;
    }

    if (remove_lfn_entries(fs, fs->cwd_cluster,
                           entry_offset) != 0) {
        printf("Error: could not remove long-name entries\n");
        return;
    }

    if (free_cluster_chain(fs, entry_cluster(&entry)) != 0)
        return;
    mark_entry_deleted(fs, entry_offset);
}

void cmd_rmdir(FileSystem *fs, const char *dirname)
{
    if (!valid_delete_name(dirname))
        return;

    DirEntry entry;
    uint32_t entry_offset = 0;
    if (find_entry(fs, fs->cwd_cluster, dirname, &entry, &entry_offset) != 0) {
        printf("Error: '%s' does not exist\n", dirname);
        return;
    }
    if (!(entry.DIR_Attr & ATTR_DIRECTORY)) {
        printf("Error: '%s' is not a directory\n", dirname);
        return;
    }

    uint32_t dir_cluster = entry_cluster(&entry);
    if (!directory_is_empty(fs, dir_cluster)) {
        printf("Error: directory '%s' is not empty\n", dirname);
        return;
    }

    char path[512];
    if (build_canonical_path(fs, &entry, path) != 0) {
        printf("Error: path too long\n");
        return;
    }
    if (open_file_is_open_in_directory(fs, path)) {
        printf("Error: directory '%s' contains an open file\n", dirname);
        return;
    }

    if (remove_lfn_entries(fs, fs->cwd_cluster,
                           entry_offset) != 0) {
        printf("Error: could not remove long-name entries\n");
        return;
    }

    if (free_cluster_chain(fs, dir_cluster) != 0)
        return;
    mark_entry_deleted(fs, entry_offset);
}
