#include <aniketos/report.h>

#include <aniketos/fs.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

enum { kPathMax = 1024, kNameMax = 128 };

typedef struct Buffer {
  char *data;
  size_t cap;
  size_t len;
} Buffer;

static void append(Buffer *out, const char *text, size_t length) {
  if (out->len + 1 >= out->cap)
    return;
  const size_t room = out->cap - 1 - out->len;
  if (length > room)
    length = room;
  memcpy(out->data + out->len, text, length);
  out->len += length;
  out->data[out->len] = '\0';
}

static void append_str(Buffer *out, const char *text) {
  append(out, text, strlen(text));
}

static int to_lower(int c) { return c >= 'A' && c <= 'Z' ? c + ('a' - 'A') : c; }

static bool is_digit(int c) { return c >= '0' && c <= '9'; }

static bool is_hex(int c) {
  return is_digit(c) || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
}

static bool is_word(int c) {
  return is_digit(c) || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
         c == '_';
}

static const char *const kLabels[] = {
    "username",      "user_name",    "user name",   "user",
    "online_id",     "online-id",    "onlineid",    "online id",
    "account_id",    "accountid",    "account id",  "account",
    "psn_id",        "psn",          "npid",        "np_id",
    "e-mail",        "email",        "mail",        "idps",
    "open_psid",     "openpsid",     "psid",        "serial_number",
    "serial number", "serialno",     "serial",      "nickname",
    "console_name",  "console name", "hostname",    "host",
    "ssid",          "mac",          "ip_address",  "ip address",
    "ipaddr",        "ip_addr",      "ip",
};

static size_t match_ci(const char *text, size_t length, const char *word) {
  size_t i = 0;
  for (; word[i]; ++i) {
    if (i >= length || to_lower((unsigned char)text[i]) != word[i])
      return 0;
  }
  return i;
}

static size_t scrub_labelled_value(Buffer *out, const char *at, size_t left) {
  for (size_t k = 0; k < sizeof(kLabels) / sizeof(kLabels[0]); ++k) {
    const size_t label = match_ci(at, left, kLabels[k]);
    if (label == 0 || (label < left && is_word((unsigned char)at[label])))
      continue;
    size_t i = label;
    while (i < left && (at[i] == ' ' || at[i] == '\t'))
      ++i;
    size_t separator = 0;
    if (i + 1 < left && at[i] == '=' && at[i + 1] == '>')
      separator = 2;
    else if (i < left && (at[i] == '=' || at[i] == ':'))
      separator = 1;
    if (separator == 0)
      continue;
    i += separator;
    while (i < left && (at[i] == ' ' || at[i] == '\t'))
      ++i;
    size_t end = i;
    if (end < left && (at[end] == '"' || at[end] == '\'')) {
      const char quote = at[end++];
      while (end < left && at[end] != quote && at[end] != '\n')
        ++end;
      if (end < left && at[end] == quote)
        ++end;
    } else {
      while (end < left && at[end] != ' ' && at[end] != '\t' &&
             at[end] != '\n' && at[end] != '\r' && at[end] != ',' &&
             at[end] != ';' && at[end] != ')' && at[end] != ']' &&
             at[end] != '}')
        ++end;
    }
    if (end == i)
      continue;
    append(out, at, i);
    append_str(out, "[redacted]");
    return end;
  }
  return 0;
}

static size_t match_ipv4(const char *at, size_t left) {
  size_t i = 0;
  for (int part = 0; part < 4; ++part) {
    size_t digits = 0;
    while (i < left && is_digit((unsigned char)at[i]) && digits < 4) {
      ++i;
      ++digits;
    }
    if (digits == 0 || digits > 3)
      return 0;
    if (part < 3) {
      if (i >= left || at[i] != '.')
        return 0;
      ++i;
    }
  }
  if (i < left && (is_word((unsigned char)at[i]) ||
                   (at[i] == '.' && i + 1 < left &&
                    is_digit((unsigned char)at[i + 1]))))
    return 0;
  return i;
}

static size_t match_hw_or_ipv6(const char *at, size_t left) {
  size_t i = 0, colons = 0, dashes = 0, hex = 0;
  bool double_colon = false;
  while (i < left &&
         (is_hex((unsigned char)at[i]) || at[i] == ':' || at[i] == '-')) {
    if (at[i] == ':') {
      ++colons;
      if (i > 0 && at[i - 1] == ':')
        double_colon = true;
    } else if (at[i] == '-') {
      ++dashes;
    } else {
      ++hex;
    }
    ++i;
  }
  while (i > 0 && (at[i - 1] == ':' || at[i - 1] == '-')) {
    if (at[i - 1] == ':')
      --colons;
    else
      --dashes;
    --i;
  }
  if (i < left && is_word((unsigned char)at[i]))
    return 0;
  if (dashes == 5 && colons == 0 && hex == 12 && i == 17)
    return i;
  if (dashes == 0 && hex >= 2 &&
      (colons >= 5 || (double_colon && colons >= 2)))
    return i;
  return 0;
}

static size_t match_word_ci(const char *at, size_t left, const char *word) {
  const size_t n = strlen(word);
  if (n < 3 || n > left)
    return 0;
  for (size_t i = 0; i < n; ++i) {
    if (to_lower((unsigned char)at[i]) != to_lower((unsigned char)word[i]))
      return 0;
  }
  if (n < left && is_word((unsigned char)at[n]))
    return 0;
  return n;
}

size_t aniketos_report_sanitize(const char *in, size_t in_len, char *out,
                                size_t out_cap, const char *const *words) {
  if (!out || out_cap == 0)
    return 0;
  Buffer buffer = {out, out_cap, 0};
  out[0] = '\0';
  if (!in)
    return 0;

  static const char kHome[] = "/user/home/";
  const size_t home_len = sizeof(kHome) - 1;
  size_t i = 0;
  while (i < in_len && buffer.len + 1 < buffer.cap) {
    const char *at = in + i;
    const size_t left = in_len - i;
    const bool word_start = i == 0 || !is_word((unsigned char)in[i - 1]);

    if (left > home_len && memcmp(at, kHome, home_len) == 0 &&
        is_hex((unsigned char)at[home_len])) {
      size_t end = home_len;
      while (end < left && is_hex((unsigned char)at[end]))
        ++end;
      append(&buffer, at, home_len);
      append_str(&buffer, "[user]");
      i += end;
      continue;
    }

    if (word_start) {
      size_t used = scrub_labelled_value(&buffer, at, left);
      if (used) {
        i += used;
        continue;
      }
      for (const char *const *word = words; word && *word; ++word) {
        used = match_word_ci(at, left, *word);
        if (used)
          break;
      }
      if (used) {
        append_str(&buffer, "[user]");
        i += used;
        continue;
      }
      if ((used = match_ipv4(at, left)) != 0) {
        append_str(&buffer, "[ip]");
        i += used;
        continue;
      }
      if ((used = match_hw_or_ipv6(at, left)) != 0) {
        append_str(&buffer, "[addr]");
        i += used;
        continue;
      }
      size_t run = 0;
      bool decimal = true;
      while (run < left && is_hex((unsigned char)at[run])) {
        decimal = decimal && is_digit((unsigned char)at[run]);
        ++run;
      }
      if (run > 0 && (run == left || !is_word((unsigned char)at[run])) &&
          (run >= 32 || (decimal && run >= 16))) {
        append_str(&buffer, decimal ? "[number]" : "[id]");
        i += run;
        continue;
      }
      if (run > 0) {
        append(&buffer, at, run);
        i += run;
        continue;
      }
    }
    append(&buffer, at, 1);
    ++i;
  }
  return buffer.len;
}

static bool valid_kind(const char *kind) {
  if (!kind || !kind[0] || strlen(kind) > 48)
    return false;
  for (const char *p = kind; *p; ++p) {
    if (!(is_digit((unsigned char)*p) || (*p >= 'a' && *p <= 'z') ||
          *p == '-'))
      return false;
  }
  return true;
}

bool aniketos_report_is_file_name(const char *name) {
  const size_t n = strlen(name);
  return n > 4 && n < kNameMax && name[0] != '.' &&
         strcmp(name + n - 4, ".txt") == 0;
}

static void prune(const char *dir) {
  DIR *handle = opendir(dir);
  if (!handle)
    return;

  char newest[ANIKETOS_REPORT_MAX_FILES][kNameMax];
  size_t kept = 0;
  bool overflowed = false;
  struct dirent *entry;
  while ((entry = readdir(handle)) != NULL) {
    if (!aniketos_report_is_file_name(entry->d_name))
      continue;
    const char *name = entry->d_name;
    size_t position;
    if (kept < ANIKETOS_REPORT_MAX_FILES) {
      position = kept++;
    } else {
      overflowed = true;
      if (strcmp(name, newest[0]) <= 0)
        continue;
      for (size_t i = 1; i < kept; ++i)
        strcpy(newest[i - 1], newest[i]);
      position = kept - 1;
    }
    while (position > 0 && strcmp(name, newest[position - 1]) < 0) {
      strcpy(newest[position], newest[position - 1]);
      --position;
    }
    strcpy(newest[position], name);
  }
  closedir(handle);
  if (!overflowed)
    return;

  for (;;) {
    handle = opendir(dir);
    if (!handle)
      return;
    char victim[kPathMax];
    bool found = false;
    while ((entry = readdir(handle)) != NULL) {
      if (!aniketos_report_is_file_name(entry->d_name))
        continue;
      bool is_newest = false;
      for (size_t i = 0; i < kept; ++i) {
        if (strcmp(entry->d_name, newest[i]) == 0) {
          is_newest = true;
          break;
        }
      }
      if (is_newest)
        continue;
      const int length =
          snprintf(victim, sizeof(victim), "%s/%s", dir, entry->d_name);
      if (length > 0 && (size_t)length < sizeof(victim)) {
        found = true;
        break;
      }
    }
    closedir(handle);
    if (!found || unlink(victim) != 0)
      return;
  }
}

bool aniketos_report_write(const char *dir, const char *kind, const char *build,
                           const char *body) {
  if (!dir || dir[0] != '/' || !valid_kind(kind))
    return false;

  char *text = malloc(ANIKETOS_REPORT_MAX_BYTES + 1);
  if (!text)
    return false;
  const long long now = (long long)time(NULL);
  const int header =
      snprintf(text, ANIKETOS_REPORT_MAX_BYTES + 1,
               ANIKETOS_REPORT_MAGIC "\nkind: %s\nbuild: %s\ntime: %lld\n"
                                      "---\n",
               kind, build && build[0] ? build : "unknown", now);
  if (header <= 0 || header >= (int)ANIKETOS_REPORT_MAX_BYTES) {
    free(text);
    return false;
  }
  const size_t length =
      (size_t)header +
      aniketos_report_sanitize(body ? body : "", body ? strlen(body) : 0,
                               text + header,
                               ANIKETOS_REPORT_MAX_BYTES + 1 - (size_t)header,
                               NULL);

  static unsigned sequence = 0;
  char path[kPathMax];
  const int path_length =
      snprintf(path, sizeof(path), "%s/%010lld-%d-%03u-%s.txt", dir, now,
               (int)getpid(), sequence++ % 1000u, kind);
  bool ok = path_length > 0 && (size_t)path_length < sizeof(path) &&
            mkdir_tree(dir) && write_file_atomic(path, text, length);
  free(text);
  if (ok)
    prune(dir);
  return ok;
}

AniketosReportRead aniketos_report_read(const char *path, char *out,
                                        size_t *length) {
  const int fd = open(path, O_RDONLY | O_NOFOLLOW);
  if (fd < 0)
    return ANIKETOS_REPORT_READ_FAILED;
  size_t total = 0;
  while (total < ANIKETOS_REPORT_MAX_BYTES) {
    const ssize_t got =
        read(fd, out + total, ANIKETOS_REPORT_MAX_BYTES - total);
    if (got == 0)
      break;
    if (got < 0 && errno == EINTR)
      continue;
    if (got < 0) {
      close(fd);
      return ANIKETOS_REPORT_READ_FAILED;
    }
    total += (size_t)got;
  }
  close(fd);
  *length = total;
  const size_t magic_length = strlen(ANIKETOS_REPORT_MAGIC);
  return total >= magic_length &&
                 memcmp(out, ANIKETOS_REPORT_MAGIC, magic_length) == 0
             ? ANIKETOS_REPORT_READ_OK
             : ANIKETOS_REPORT_READ_NOT_OURS;
}

size_t aniketos_report_append_tail(char *out, size_t out_cap, const char *label,
                                   const char *path, size_t max_bytes) {
  if (!out || out_cap == 0)
    return 0;
  const size_t length = strnlen(out, out_cap - 1);
  out[length] = '\0';
  if (!path || max_bytes == 0)
    return length;
  const int fd = open(path, O_RDONLY | O_NOFOLLOW);
  if (fd < 0)
    return length;
  struct stat st;
  if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size <= 0) {
    close(fd);
    return length;
  }
  const size_t file_size = (size_t)st.st_size;
  const bool cut = file_size > max_bytes;
  const size_t start = cut ? file_size - max_bytes - 1 : 0;
  const size_t want = cut ? max_bytes + 1 : file_size;
  char *chunk = malloc(want + 1);
  ssize_t got = -1;
  if (chunk && lseek(fd, (off_t)start, SEEK_SET) == (off_t)start) {
    do {
      got = read(fd, chunk, want);
    } while (got < 0 && errno == EINTR);
  }
  close(fd);
  if (got <= 0) {
    free(chunk);
    return length;
  }
  chunk[got] = '\0';
  const char *text = chunk;
  if (cut) {
    const char *newline = memchr(chunk, '\n', (size_t)got);
    text = newline ? newline + 1 : chunk + 1;
  }
  const size_t text_length = strnlen(text, (size_t)got - (size_t)(text - chunk));
  Buffer sink = {out, out_cap, length};
  append_str(&sink, "== ");
  append_str(&sink, label ? label : path);
  append_str(&sink, " ==\n");
  append(&sink, text, text_length);
  if (text_length > 0 && text[text_length - 1] != '\n')
    append_str(&sink, "\n");
  free(chunk);
  return sink.len;
}
