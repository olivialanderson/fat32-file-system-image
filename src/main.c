#include <stdio.h>
#include <string.h>

#include "create.h"
#include "delete.h"
#include "fat32.h"
#include "lexer.h"
#include "navigation.h"
#include "read.h"
#include "update.h"

int main(int argc, char *argv[])
{
    if (argc != 2) {
        fprintf(stderr, "Usage: %s [FAT32 IMAGE]\n", argv[0]);
        return 1;
    }

    FileSystem fs;
    if (mount_image(&fs, argv[1]) != 0)
        return 1;

    while (1) {
        printf("%s%s> ", fs.image_name, fs.cwd_path);
        fflush(stdout);

        char *input = get_input();
        if (input == NULL)      /* Ctrl-D / end of input */
            break;

        tokenlist *tokens = get_tokens(input);
        free(input);

        if (tokens->size == 0) {
            free_tokens(tokens);
            continue;
        }

        char *cmd = tokens->items[0];

        if (strcmp(cmd, "exit") == 0) {
            free_tokens(tokens);
            break;
        } else if (strcmp(cmd, "info") == 0) {
            if (tokens->size != 1)
                printf("Error: info takes no arguments\n");
            else
                cmd_info(&fs);
        } else if (strcmp(cmd, "ls") == 0) {
            if (tokens->size != 1)
                printf("Error: ls takes no arguments\n");
            else
                cmd_ls(&fs);
        } else if (strcmp(cmd, "cd") == 0) {
            if (tokens->size != 2)
                printf("Error: usage: cd [DIRNAME]\n");
            else
                cmd_cd(&fs, tokens->items[1]);
        } else if (strcmp(cmd, "mkdir") == 0) {
            if (tokens->size != 2)
                printf("Error: usage: mkdir [DIRNAME]\n");
            else
                cmd_mkdir(&fs, tokens->items[1]);
        } else if (strcmp(cmd, "creat") == 0) {
            if (tokens->size != 2)
                printf("Error: usage: creat [FILENAME]\n");
            else
                cmd_creat(&fs, tokens->items[1]);
        } else if (strcmp(cmd, "open") == 0) {
            if (tokens->size != 3)
                printf("Error: usage: open [FILENAME] [-r|-w|-rw|-wr]\n");
            else
                cmd_open(&fs, tokens->items[1], tokens->items[2]);
        } else if (strcmp(cmd, "close") == 0) {
            if (tokens->size != 2)
                printf("Error: usage: close [FILENAME]\n");
            else
                cmd_close(&fs, tokens->items[1]);
        } else if (strcmp(cmd, "lsof") == 0) {
            if (tokens->size != 1)
                printf("Error: lsof takes no arguments\n");
            else
                cmd_lsof(&fs);
        } else if (strcmp(cmd, "lseek") == 0) {
            if (tokens->size != 3)
                printf("Error: usage: lseek [FILENAME] [OFFSET]\n");
            else
                cmd_lseek(&fs, tokens->items[1], tokens->items[2]);
        } else if (strcmp(cmd, "read") == 0) {
            if (tokens->size != 3)
                printf("Error: usage: read [FILENAME] [SIZE]\n");
            else
                cmd_read(&fs, tokens->items[1], tokens->items[2]);
        } else if (strcmp(cmd, "write") == 0) {
            if (tokens->size != 3)
                printf("Error: usage: write [FILENAME] \"[STRING]\"\n");
            else
                cmd_write(&fs, tokens->items[1], tokens->items[2]);
        } else if (strcmp(cmd, "mv") == 0) {
            if (tokens->size != 3)
                printf("Error: usage: mv [SOURCE] [DEST]\n");
            else
                cmd_mv(&fs, tokens->items[1], tokens->items[2]);
        } else if (strcmp(cmd, "rm") == 0) {
            if (tokens->size != 2)
                printf("Error: usage: rm [FILENAME]\n");
            else
                cmd_rm(&fs, tokens->items[1]);
        } else if (strcmp(cmd, "rmdir") == 0) {
            if (tokens->size != 2)
                printf("Error: usage: rmdir [DIRNAME]\n");
            else
                cmd_rmdir(&fs, tokens->items[1]);
        } else {
            printf("Error: unknown command '%s'\n", cmd);
        }

        free_tokens(tokens);
    }

    unmount_image(&fs);
    return 0;
}
