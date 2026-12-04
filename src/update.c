#include "update.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>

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

static int build_path(FileSystem *fs, const DirEntry *entry,
                      char path[512])
{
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

static int save_entry(FileSystem *fs, DirEntry *entry,
                      uint32_t entry_offset)
{
    if (fseek(fs->fp, entry_offset, SEEK_SET) != 0 ||
        fwrite(entry, sizeof(DirEntry), 1, fs->fp) != 1 ||
        fflush(fs->fp) != 0) {
        printf("Error: could not update directory entry\n");
        return -1;
    }

    return 0;
}

void cmd_write(FileSystem *fs, const char *filename, const char *data)
{
    DirEntry entry;
    uint32_t entry_offset;
    char path[512];

    if (find_entry(fs, fs->cwd_cluster, filename,
                   &entry, &entry_offset) != 0) {
        printf("Error: '%s' does not exist\n", filename);
        return;
    }

    if (entry.DIR_Attr & ATTR_DIRECTORY) {
        printf("Error: '%s' is a directory\n", filename);
        return;
    }

    if (build_path(fs, &entry, path) != 0)
        return;

    OpenFileEntry *file = find_open_file_by_path(fs, path);

    if (file == NULL) {
        printf("Error: '%s' is not open\n", filename);
        return;
    }

    if (strchr(file->mode, 'w') == NULL) {
        printf("Error: '%s' is not open for writing\n", filename);
        return;
    }

    size_t length = strlen(data);

    if (file->offset > file->size ||
        length > UINT32_MAX - file->offset) {
        printf("Error: invalid write range\n");
        return;
    }

    if (length == 0)
        return;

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

    if (cluster == 0) {
        if (file->size != 0) {
            printf("Error: invalid cluster chain\n");
            return;
        }

        cluster = alloc_cluster(fs);

        if (cluster == 0) {
            printf("Error: no free space on the image\n");
            return;
        }

        entry.DIR_FstClusHI = (uint16_t)(cluster >> 16);
        entry.DIR_FstClusLO = (uint16_t)(cluster & 0xFFFF);

        if (save_entry(fs, &entry, entry_offset) != 0)
            return;

        file->first_cluster = cluster;
    }

    uint32_t skip = file->offset / cluster_size;
    uint32_t position = file->offset % cluster_size;
    uint32_t visited = 0;

    for (uint32_t i = 0; i < skip; i++) {
        if (cluster < 2 || cluster > last_cluster ||
            cluster >= 0x0FFFFFF0 ||
            ++visited > last_cluster - 1) {
            printf("Error: invalid cluster chain\n");
            return;
        }

        uint32_t next = get_fat_entry(fs, cluster);

        if (next >= END_OF_CHAIN) {
            if (file->offset != file->size ||
                position != 0 || i + 1 != skip) {
                printf("Error: invalid cluster chain\n");
                return;
            }

            next = alloc_cluster(fs);

            if (next == 0) {
                printf("Error: no free space on the image\n");
                return;
            }

            set_fat_entry(fs, cluster, next);
        }

        cluster = next;
    }

    size_t written = 0;

    while (written < length) {
        if (cluster < 2 || cluster > last_cluster ||
            cluster >= 0x0FFFFFF0 ||
            ++visited > last_cluster - 1) {
            printf("Error: invalid cluster chain\n");
            break;
        }

        size_t amount = cluster_size - position;

        if (amount > length - written)
            amount = length - written;

        if (fseek(fs->fp, (long)cluster_to_offset(fs, cluster) +
                  position, SEEK_SET) != 0) {
            printf("Error: could not seek in image\n");
            break;
        }

        size_t bytes = fwrite(data + written, 1, amount, fs->fp);

        written += bytes;
        file->offset += bytes;

        if (file->offset > file->size)
            file->size = file->offset;

        if (bytes != amount) {
            printf("Error: could not write to image\n");
            break;
        }

        position = 0;

        if (written < length) {
            uint32_t next = get_fat_entry(fs, cluster);

            if (next >= END_OF_CHAIN) {
                if (file->offset < file->size) {
                    printf("Error: invalid cluster chain\n");
                    break;
                }

                next = alloc_cluster(fs);

                if (next == 0) {
                    printf("Error: no free space on the image\n");
                    break;
                }

                set_fat_entry(fs, cluster, next);
            }

            cluster = next;
        }
    }

    entry.DIR_FileSize = file->size;
    save_entry(fs, &entry, entry_offset);
}

static int valid_move_name(const char *name)
{
    if (!valid_short_name(name)) {
        printf("Error: invalid name '%s'\n", name);
        return 0;
    }
    return 1;
}

static int mark_moved_entry(FileSystem *fs, uint32_t offset)
{
    uint8_t deleted = ENTRY_DELETED;

    if (fseek(fs->fp, offset, SEEK_SET) != 0 ||
        fwrite(&deleted, 1, 1, fs->fp) != 1 ||
        fflush(fs->fp) != 0) {
        printf("Error: could not remove old directory entry\n");
        return -1;
    }

    return 0;
}

void cmd_mv(FileSystem *fs, const char *source, const char *dest)
{
    DirEntry src_entry;
    DirEntry dest_entry;
    uint32_t src_offset;
    char src_path[512];

    if (!valid_move_name(source) || !valid_move_name(dest))
        return;

    if (find_entry(fs, fs->cwd_cluster, source,
                   &src_entry, &src_offset) != 0) {
        printf("Error: '%s' does not exist\n", source);
        return;
    }

    if (build_path(fs, &src_entry, src_path) != 0)
        return;

    if (open_file_is_open(fs, src_path)) {
        printf("Error: '%s' is open\n", source);
        return;
    }

    int is_directory = src_entry.DIR_Attr & ATTR_DIRECTORY;

    if (is_directory &&
        open_file_is_open_in_directory(fs, src_path)) {
        printf("Error: directory contains open files\n");
        return;
    }

    if (find_entry(fs, fs->cwd_cluster, dest,
                   &dest_entry, NULL) != 0) {
        if (remove_lfn_entries(fs, fs->cwd_cluster,
                               src_offset) != 0) {
            printf("Error: could not remove old long-name entries\n");
            return;
        }

        to_short_name(dest, src_entry.DIR_Name);
        src_entry.DIR_NTRes = 0;
        save_entry(fs, &src_entry, src_offset);
        return;
    }

    if (!(dest_entry.DIR_Attr & ATTR_DIRECTORY)) {
        printf("Error: destination '%s' is a file\n", dest);
        return;
    }

    uint32_t dest_cluster = entry_cluster(&dest_entry);
    uint32_t src_cluster = entry_cluster(&src_entry);

    if (is_directory && src_cluster == dest_cluster) {
        printf("Error: cannot move a directory into itself\n");
        return;
    }

    if (dest_cluster < 2 || dest_cluster >= 0x0FFFFFF0) {
        printf("Error: invalid destination cluster\n");
        return;
    }

    char src_name[13];
    DirEntry existing;

    format_name(&src_entry, src_name);

    if (find_entry(fs, dest_cluster, src_name,
                   &existing, NULL) == 0) {
        printf("Error: '%s' already exists in destination\n",
               src_name);
        return;
    }

    DirEntry parent_entry;
    DirEntry old_parent_entry;
    uint32_t parent_offset = 0;

    if (is_directory) {
        if (find_entry(fs, src_cluster, "..",
                       &parent_entry, &parent_offset) != 0) {
            printf("Error: missing parent directory entry\n");
            return;
        }

        old_parent_entry = parent_entry;
    }

    uint32_t new_offset;

    src_entry.DIR_NTRes = 0;

    if (add_dir_entry_at(fs, dest_cluster, &src_entry,
                         &new_offset) != 0) {
        printf("Error: no free space in destination\n");
        return;
    }

    if (remove_lfn_entries(fs, fs->cwd_cluster,
                           src_offset) != 0) {
        printf("Error: could not remove old long-name entries\n");
        mark_moved_entry(fs, new_offset);
        return;
    }

    if (is_directory) {
        parent_entry.DIR_FstClusHI =
            (uint16_t)(dest_cluster >> 16);
        parent_entry.DIR_FstClusLO =
            (uint16_t)(dest_cluster & 0xFFFF);

        if (save_entry(fs, &parent_entry, parent_offset) != 0) {
            save_entry(fs, &old_parent_entry, parent_offset);
            mark_moved_entry(fs, new_offset);
            return;
        }
    }

    if (mark_moved_entry(fs, src_offset) != 0) {
        if (is_directory)
            save_entry(fs, &old_parent_entry, parent_offset);

        mark_moved_entry(fs, new_offset);
    }
}
