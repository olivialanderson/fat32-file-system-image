#include "lexer.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Reads one line from stdin. Returns NULL at end of input. */
char *get_input(void)
{
    char *buffer = NULL;
    int bufsize = 0;
    char line[5];

    while (fgets(line, 5, stdin) != NULL) {
        int addby = 0;
        char *newln = strchr(line, '\n');
        if (newln != NULL)
            addby = newln - line;
        else
            addby = 5 - 1;
        buffer = (char *)realloc(buffer, bufsize + addby);
        memcpy(&buffer[bufsize], line, addby);
        bufsize += addby;
        if (newln != NULL)
            break;
    }

    if (buffer == NULL && feof(stdin))
        return NULL;

    buffer = (char *)realloc(buffer, bufsize + 1);
    buffer[bufsize] = 0;
    return buffer;
}

tokenlist *new_tokenlist(void)
{
    tokenlist *tokens = (tokenlist *)malloc(sizeof(tokenlist));
    tokens->size = 0;
    tokens->items = (char **)malloc(sizeof(char *));
    tokens->items[0] = NULL; /* make NULL terminated */
    return tokens;
}

void add_token(tokenlist *tokens, char *item)
{
    int i = tokens->size;

    tokens->items = (char **)realloc(tokens->items, (i + 2) * sizeof(char *));
    tokens->items[i] = (char *)malloc(strlen(item) + 1);
    tokens->items[i + 1] = NULL;
    strcpy(tokens->items[i], item);

    tokens->size += 1;
}

tokenlist *get_tokens(char *input)
{
    tokenlist *tokens = new_tokenlist();
    char *p = input;

    while (*p) {
        while (*p == ' ' || *p == '\t')
            p++;

        if (*p == '\0')
            break;

        if (*p == '"') {
            p++;
            char *start = p;

            while (*p && *p != '"')
                p++;

            if (*p != '"') {
                printf("Error: unmatched quotation mark\n");
                free_tokens(tokens);
                return new_tokenlist();
            }

            *p = '\0';
            add_token(tokens, start);
            p++;

            if (*p && *p != ' ' && *p != '\t') {
                printf("Error: invalid quoted argument\n");
                free_tokens(tokens);
                return new_tokenlist();
            }
        } else {
            char *start = p;

            while (*p && *p != ' ' && *p != '\t')
                p++;

            if (*p) {
                *p = '\0';
                p++;
            }

            add_token(tokens, start);
        }
    }

    return tokens;
}

void free_tokens(tokenlist *tokens)
{
    for (size_t i = 0; i < tokens->size; i++)
        free(tokens->items[i]);
    free(tokens->items);
    free(tokens);
}
