#pragma once

#include "fat32.h"

void cmd_write(FileSystem *fs, const char *filename, const char *data);
void cmd_mv(FileSystem *fs, const char *source, const char *dest);
