#pragma once

#include <stdint.h>
#include <stdio.h>

/* Boot sector fields we care about (BPB = BIOS Parameter Block).
 * Packed so the struct matches the on-disk byte layout exactly. */
typedef struct __attribute__((packed)) {
    uint8_t  BS_jmpBoot[3];
    uint8_t  BS_OEMName[8];
    uint16_t BPB_BytsPerSec;   /* offset 11 */
    uint8_t  BPB_SecPerClus;   /* offset 13 */
    uint16_t BPB_RsvdSecCnt;   /* offset 14 */
    uint8_t  BPB_NumFATs;      /* offset 16 */
    uint16_t BPB_RootEntCnt;
    uint16_t BPB_TotSec16;
    uint8_t  BPB_Media;
    uint16_t BPB_FATSz16;
    uint16_t BPB_SecPerTrk;
    uint16_t BPB_NumHeads;
    uint32_t BPB_HiddSec;
    uint32_t BPB_TotSec32;     /* offset 32 */
    uint32_t BPB_FATSz32;      /* offset 36 */
    uint16_t BPB_ExtFlags;
    uint16_t BPB_FSVer;
    uint32_t BPB_RootClus;     /* offset 44 */
} BootSector;

/* One 32-byte directory entry, exactly as stored on disk. */
typedef struct __attribute__((packed)) {
    uint8_t  DIR_Name[11];     /* name, padded with spaces */
    uint8_t  DIR_Attr;         /* 0x10 = directory, 0x0F = long name */
    uint8_t  DIR_NTRes;
    uint8_t  DIR_CrtTimeTenth;
    uint16_t DIR_CrtTime;
    uint16_t DIR_CrtDate;
    uint16_t DIR_LstAccDate;
    uint16_t DIR_FstClusHI;    /* high 16 bits of first cluster */
    uint16_t DIR_WrtTime;
    uint16_t DIR_WrtDate;
    uint16_t DIR_FstClusLO;    /* low 16 bits of first cluster */
    uint32_t DIR_FileSize;
} DirEntry;

#define ATTR_DIRECTORY 0x10
#define ATTR_LONG_NAME 0x0F
#define ATTR_VOLUME_ID 0x08    /* disk label, not a real file */
#define ENTRY_END      0x00    /* first name byte: no more entries */
#define ENTRY_DELETED  0xE5    /* first name byte: deleted entry */
#define END_OF_CHAIN   0x0FFFFFF8
#define EOC_MARK       0x0FFFFFFF  /* value written to end a chain */
#define ATTR_ARCHIVE   0x20        /* normal file */

/* Open-file table shared by read/update/delete commands. Gannon's
 * implementations may mutate active entries, but must leave inactive entries
 * inactive. Paths are canonical absolute FAT paths: rooted at "/", uppercase,
 * formatted as FAT 8.3 names, and without a trailing slash. Examples:
 * "/DIR1/FILE.TXT", "/A/B.TXT", and "/" for the root directory. */
#define OPEN_FILE_TABLE_SIZE 10

typedef struct {
    uint8_t active;
    char name[13];
    char mode[4];
    uint32_t offset;
    char path[512];
    uint32_t first_cluster;
    uint32_t size;
} OpenFileEntry;

/* Everything the program needs to know about the mounted image. */
typedef struct {
    FILE *fp;                  /* open handle to the image file */
    char image_name[256];      /* shown in the prompt */
    BootSector bs;
    uint32_t first_data_sector;
    uint32_t cwd_cluster;      /* cluster of the current working directory */
    char cwd_path[512];        /* e.g. "/" or "/DIR1/" */
    OpenFileEntry open_files[OPEN_FILE_TABLE_SIZE];
} FileSystem;

int  mount_image(FileSystem *fs, const char *path);
void unmount_image(FileSystem *fs);
void cmd_info(const FileSystem *fs);

/* Shared helpers other commands will build on. */
uint32_t cluster_to_offset(const FileSystem *fs, uint32_t cluster);
uint32_t get_fat_entry(const FileSystem *fs, uint32_t cluster);
uint32_t entry_cluster(const DirEntry *entry);
int find_entry(FileSystem *fs, uint32_t dir_cluster, const char *name,
               DirEntry *out, uint32_t *offset_out);
void to_short_name(const char *name, uint8_t out[11]);
int valid_short_name(const char *name);
int remove_lfn_entries(FileSystem *fs, uint32_t dir_cluster,
                       uint32_t entry_offset);
int add_dir_entry_at(FileSystem *fs, uint32_t dir_cluster,
                     const DirEntry *entry, uint32_t *offset_out);

/* Helpers that modify the image. */
void set_fat_entry(FileSystem *fs, uint32_t cluster, uint32_t value);
uint32_t alloc_cluster(FileSystem *fs);
int add_dir_entry(FileSystem *fs, uint32_t dir_cluster, const DirEntry *entry);
int free_cluster_chain(FileSystem *fs, uint32_t first_cluster);

/* Shared open-file-table infrastructure. Gannon should use
 * find_open_file_slot/by_name/by_path for open/close/lseek/read/write;
 * deletion commands use open_file_is_open and
 * open_file_is_open_in_directory. */
void init_open_file_table(FileSystem *fs);
OpenFileEntry *find_open_file_slot(FileSystem *fs);
OpenFileEntry *find_open_file_by_name(FileSystem *fs, const char *name);
OpenFileEntry *find_open_file_by_path(FileSystem *fs, const char *path);
int open_file_is_open(const FileSystem *fs, const char *path);
int open_file_is_open_in_directory(const FileSystem *fs, const char *directory_path);
