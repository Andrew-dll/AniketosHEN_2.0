/* inih -- simple .INI file parser

SPDX-License-Identifier: BSD-3-Clause

Copyright (C) 2009-2020, Ben Hoyt

inih is released under the New BSD license (see LICENSE.txt; in this repository
third_party/licenses/inih-BSD-3-Clause.txt). Go to the project
home page for more info:

https://github.com/benhoyt/inih

*/

#ifndef INI_H
#define INI_H

#include <ctype.h>
#include <fcntl.h>
#include <string.h>
#include <unistd.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MAX_LINE 256
#define MAX_PAIRS 256

typedef struct {
    char key[MAX_LINE];
    char value[MAX_LINE];
} KeyValue;

typedef struct {
    KeyValue pairs[MAX_PAIRS];
    int count;
} IniParser;

static inline void trim(char* str) {
    char* start = str;
    while (isspace((unsigned char)*start)) {
        ++start;
    }
    if (*start == '\0') {
        *str = '\0';
        return;
    }
    char* end = start + strlen(start);
    while (end > start && isspace((unsigned char)end[-1])) {
        --end;
    }
    *end = '\0';
    if (start != str) {
        memmove(str, start, (size_t)(end - start) + 1);
    }
}

static inline void ini_parse_line(IniParser* parser, char* section, char* line) {
    trim(line);
    if (line[0] == '\0' || line[0] == ';' || line[0] == '#') {
        return;
    }

    const size_t length = strlen(line);
    if (line[0] == '[' && line[length - 1] == ']') {
        const size_t section_length = length - 2;
        memmove(section, line + 1, section_length);
        section[section_length] = '\0';
        trim(section);
        return;
    }

    char* delimiter = strchr(line, '=');
    if (delimiter == NULL) {
        return;
    }
    *delimiter = '\0';

    const size_t section_length = strlen(section);
    const size_t line_length = strlen(line);
    if (section_length + 1 + line_length >= MAX_LINE) {
        return;
    }

    char key[MAX_LINE];
    memcpy(key, section, section_length);
    key[section_length] = '.';
    memcpy(key + section_length + 1, line, line_length + 1);
    trim(key);

    char* value = delimiter + 1;
    trim(value);

    if (parser->count >= MAX_PAIRS) {
        return;
    }
    KeyValue* pair = &parser->pairs[parser->count];
    const size_t key_length = strlen(key);
    const size_t value_length = strlen(value);
    memcpy(pair->key, key, key_length + 1);
    memcpy(pair->value, value, value_length + 1);
    ++parser->count;
}

static inline int ini_parser_load(IniParser* parser, const char* filename) {
    int fd = open(filename, O_RDONLY, 0);
    if (fd < 0) {
        return 0;
    }
    parser->count = 0;

    char buffer[MAX_LINE + 1];
    char section[MAX_LINE] = "";
    size_t buffered = 0;
    int eof = 0;

    while (!eof) {
        const ssize_t bytes_read =
            read(fd, buffer + buffered, sizeof(buffer) - buffered - 1);
        if (bytes_read > 0) {
            buffered += (size_t)bytes_read;
        } else {
            eof = 1;
        }
        buffer[buffered] = '\0';

        char* cursor = buffer;
        char* newline = NULL;
        while ((newline = strchr(cursor, '\n')) != NULL) {
            *newline = '\0';
            ini_parse_line(parser, section, cursor);
            cursor = newline + 1;
        }
        if (eof) {
            ini_parse_line(parser, section, cursor);
            break;
        }

        buffered = strlen(cursor);
        memmove(buffer, cursor, buffered);
        if (buffered == sizeof(buffer) - 1) {
            char discarded = '\0';
            ssize_t discard_read;
            do {
                discard_read = read(fd, &discarded, 1);
            } while (discard_read > 0 && discarded != '\n');
            buffered = 0;
            if (discard_read <= 0) {
                eof = 1;
            }
        }
    }

    close(fd);
    return 1;
}

static inline const char* ini_parser_get(IniParser* parser, const char* key,
                                         const char* default_value) {
    for (int i = 0; i < parser->count; ++i) {
        if (strcmp(parser->pairs[i].key, key) == 0) {
            return parser->pairs[i].value;
        }
    }
    return default_value;
}

#ifdef __cplusplus
}
#endif

#endif
