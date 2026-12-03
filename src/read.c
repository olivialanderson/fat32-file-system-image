#include "read.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>

static void format_name(const DirEntry *entry, char name[13])
{
    int len = 0;

    for (int i = 0; i < 8 && entry->DIR_Name[i] != ' '; i++)
        name[len++] = toupper((unsigned char)entry->DIR_Name[i]);

    if (entry->DIR_Name[8] != ' ') {
        name[len++] = '.';
        for (int i = 8; i < 11 && entry->DIR_Name[i] != ' '; i++)
            name[len++] = toupper((unsigned char)entry->DIR_Name[i]);
    }

    name[len] = '\0';
}

static int get_file_path(FileSystem *fs, const char *filename,
                         DirEntry *entry, char path[512])
{
    if (find_entry(fs, fs->cwd_cluster, filename, entry, NULL) != 0) {
        printf("Error: '%s' does not exist\n", filename);
        return -1;
    }

    if (entry->DIR_Attr & ATTR_DIRECTORY) {
        printf("Error: '%s' is a directory\n", filename);
        return -1;
    }

    char name[13];
    format_name(entry, name);

    if (strlen(fs->cwd_path) + strlen(name) + 1 > 512) {
        printf("Error: path too long\n");
        return -1;
    }

    strcpy(path, fs->cwd_path);
    strcat(path, name);
    return 0;
}

static OpenFileEntry *get_open_file(FileSystem *fs,
                                    const char *filename)
{
    DirEntry entry;
    char path[512];

    if (get_file_path(fs, filename, &entry, path) != 0)
        return NULL;

    OpenFileEntry *file = find_open_file_by_path(fs, path);

    if (file == NULL)
        printf("Error: '%s' is not open\n", filename);

    return file;
}

static int parse_number(const char *str, uint32_t *value)
{
    if (*str == '\0')
        return -1;

    for (const char *p = str; *p; p++) {
        if (!isdigit((unsigned char)*p))
            return -1;
    }

    errno = 0;
    unsigned long long number = strtoull(str, NULL, 10);

    if (errno == ERANGE || number > UINT32_MAX)
        return -1;

    *value = (uint32_t)number;
    return 0;
}

void cmd_open(FileSystem *fs, const char *filename, const char *mode)
{
    if (strcmp(mode, "-r") != 0 &&
        strcmp(mode, "-w") != 0 &&
        strcmp(mode, "-rw") != 0 &&
        strcmp(mode, "-wr") != 0) {
        printf("Error: invalid open mode\n");
        return;
    }

    DirEntry entry;
    char path[512];

    if (get_file_path(fs, filename, &entry, path) != 0)
        return;

    if (find_open_file_by_path(fs, path) != NULL) {
        printf("Error: '%s' is already open\n", filename);
        return;
    }

    OpenFileEntry *file = find_open_file_slot(fs);

    if (file == NULL) {
        printf("Error: open-file table is full\n");
        return;
    }

    memset(file, 0, sizeof(*file));
    format_name(&entry, file->name);
    strcpy(file->mode, mode);
    strcpy(file->path, path);

    file->offset = 0;
    file->first_cluster = entry_cluster(&entry);
    file->size = entry.DIR_FileSize;
    file->active = 1;
}

void cmd_close(FileSystem *fs, const char *filename)
{
    OpenFileEntry *file = get_open_file(fs, filename);

    if (file == NULL)
        return;

    file->active = 0;
}

void cmd_lsof(FileSystem *fs)
{
    int count = 0;

    for (int i = 0; i < OPEN_FILE_TABLE_SIZE; i++) {
        OpenFileEntry *file = &fs->open_files[i];

        if (!file->active)
            continue;

        printf("Index: %d, Name: %s, Mode: %s, Offset: %u, Path: %s\n",
               i, file->name, file->mode, file->offset, file->path);

        count++;
    }

    if (count == 0)
        printf("No files are open\n");
}

void cmd_lseek(FileSystem *fs, const char *filename, const char *offset)
{
    OpenFileEntry *file = get_open_file(fs, filename);

    if (file == NULL)
        return;

    uint32_t new_offset;

    if (parse_number(offset, &new_offset) != 0) {
        printf("Error: invalid offset\n");
        return;
    }

    if (new_offset > file->size) {
        printf("Error: offset exceeds file size\n");
        return;
    }

    file->offset = new_offset;
}

void cmd_read(FileSystem *fs, const char *filename, const char *size)
{
    OpenFileEntry *file = get_open_file(fs, filename);

    if (file == NULL)
        return;

    if (strchr(file->mode, 'r') == NULL) {
        printf("Error: '%s' is not open for reading\n", filename);
        return;
    }

    uint32_t remaining;

    if (parse_number(size, &remaining) != 0) {
        printf("Error: invalid read size\n");
        return;
    }

    if (file->offset > file->size) {
        printf("Error: invalid file offset\n");
        return;
    }

    if (remaining > file->size - file->offset)
        remaining = file->size - file->offset;

    if (remaining == 0) {
        printf("\n");
        return;
    }

    uint32_t cluster_size =
        fs->bs.BPB_BytsPerSec * fs->bs.BPB_SecPerClus;

    if (cluster_size == 0 ||
        fs->bs.BPB_TotSec32 <= fs->first_data_sector) {
        printf("Error: invalid file system geometry\n");
        return;
    }

    uint32_t last_cluster =
        (fs->bs.BPB_TotSec32 - fs->first_data_sector) /
        fs->bs.BPB_SecPerClus + 1;

    uint32_t cluster = file->first_cluster;
    uint32_t skip = file->offset / cluster_size;
    uint32_t position = file->offset % cluster_size;
    uint32_t visited = 0;

    for (uint32_t i = 0; i < skip; i++) {
        if (cluster < 2 || cluster > last_cluster ||
            cluster >= 0x0FFFFFF0 || ++visited > last_cluster - 1) {
            printf("Error: invalid cluster chain\n");
            return;
        }

        cluster = get_fat_entry(fs, cluster);
    }

    unsigned char buffer[4096];

    while (remaining > 0) {
        if (cluster < 2 || cluster > last_cluster ||
            cluster >= 0x0FFFFFF0 || ++visited > last_cluster - 1) {
            printf("\nError: invalid cluster chain\n");
            return;
        }

        uint32_t amount = cluster_size - position;

        if (amount > remaining)
            amount = remaining;

        if (fseek(fs->fp, (long)cluster_to_offset(fs, cluster) +
                  position, SEEK_SET) != 0) {
            printf("\nError: could not seek in image\n");
            return;
        }

        while (amount > 0) {
            size_t chunk = amount;

            if (chunk > sizeof(buffer))
                chunk = sizeof(buffer);

            size_t bytes = fread(buffer, 1, chunk, fs->fp);

            if (bytes > 0) {
                fwrite(buffer, 1, bytes, stdout);
                file->offset += bytes;
                remaining -= bytes;
                amount -= bytes;
            }

            if (bytes != chunk) {
                printf("\nError: could not read image\n");
                return;
            }
        }

        position = 0;

        if (remaining > 0)
            cluster = get_fat_entry(fs, cluster);
    }

    printf("\n");
}
