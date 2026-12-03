#pragma once

#include "fat32.h"

void cmd_open(FileSystem *fs, const char *filename, const char *mode);
void cmd_close(FileSystem *fs, const char *filename);
void cmd_lsof(FileSystem *fs);
void cmd_lseek(FileSystem *fs, const char *filename, const char *offset);
void cmd_read(FileSystem *fs, const char *filename, const char *size);
