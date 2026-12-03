#pragma once

#include "fat32.h"

void cmd_rm(FileSystem *fs, const char *filename);
void cmd_rmdir(FileSystem *fs, const char *dirname);
