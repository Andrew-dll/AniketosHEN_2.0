/* Copyright (C) 2026 OnionHEN / LightningMods */
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/time.h>
#include <unistd.h>

#include <aniketos/elfldr.h>
#include <aniketos/system_tmp.h>
#include <ps5/kernel.h>

#include "elfldr_remote.h"

#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0x20000
#endif

#ifndef SO_NOSIGPIPE
#define SO_NOSIGPIPE 0x1022
#endif

#ifndef EADDRINUSE
#define EADDRINUSE 48
#endif

#define PAYLOAD_MAGIC_ELF 0x464C457F
#define PAYLOAD_MAGIC_URI_FILE 0x656C6966
#define PAYLOAD_MAGIC_ANIKETOS 0x6F696E6F

#define PTRACE_AUTHID 0x4800000000010003

static void write_pid_file(const char *path) {
  mkdir(ANIKETOS_SYSTEM_TMP_ROOT, 0777);
  mkdir(ANIKETOS_SYSTEM_TMP_PID_ROOT, 0777);
  const int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0666);
  if (fd < 0) {
    return;
  }
  char buffer[32];
  const int length = snprintf(buffer, sizeof(buffer), "%d", getpid());
  if (length > 0) {
    (void)write(fd, buffer, (size_t)length);
  }
  close(fd);
}

static void write_state_file(void) {
  write_pid_file(ANIKETOS_SYSTEM_TMP_ELFLDR_STATE);
}

static void set_launch_busy(bool busy) {
  if (!busy) {
    unlink(ANIKETOS_SYSTEM_TMP_ELFLDR_BUSY);
    return;
  }
  write_pid_file(ANIKETOS_SYSTEM_TMP_ELFLDR_BUSY);
}

static void send_text(int fd, const char *text) {
  const size_t length = strlen(text);
  size_t offset = 0;
  while (offset < length) {
    const ssize_t sent =
        send(fd, text + offset, length - offset, MSG_NOSIGNAL);
    if (sent < 0 && errno == EINTR) {
      continue;
    }
    if (sent <= 0) {
      return;
    }
    offset += (size_t)sent;
  }
}

static int hexval(char c) {
  if (c >= '0' && c <= '9') {
    return c - '0';
  }
  if (c >= 'a' && c <= 'f') {
    return c - 'a' + 10;
  }
  if (c >= 'A' && c <= 'F') {
    return c - 'A' + 10;
  }
  return -1;
}

static char *uri_decode(const char *src, size_t length) {
  char *out = (char *)malloc(length + 1);
  if (!out) {
    return NULL;
  }
  char *dst = out;
  for (size_t i = 0; i < length; ++i) {
    if (src[i] == '%' && i + 2 < length) {
      const int hi = hexval(src[i + 1]);
      const int lo = hexval(src[i + 2]);
      if (hi >= 0 && lo >= 0) {
        *dst++ = (char)((hi << 4) | lo);
        i += 2;
        continue;
      }
    }
    *dst++ = src[i];
  }
  *dst = '\0';
  return out;
}

static char *uri_get_path(const char *uri) {
  if (!uri || strncmp(uri, "file:", 5) != 0) {
    return NULL;
  }
  const char *begin = uri + 5;
  if (*begin != '/') {
    return NULL;
  }
  return uri_decode(begin, strcspn(begin, "?#"));
}

static char *uri_get_filename(const char *uri) {
  if (!uri || !uri[0]) {
    return NULL;
  }
  const size_t length = strcspn(uri, "?#");
  const char *end = uri + length;
  const char *begin = uri;
  for (const char *p = uri; p < end; ++p) {
    if (*p == '/') {
      begin = p + 1;
    }
  }
  if (begin >= end) {
    return NULL;
  }
  return uri_decode(begin, (size_t)(end - begin));
}

static char *uri_get_param(const char *uri, const char *name) {
  if (!uri || !name) {
    return NULL;
  }
  const char *p = strchr(uri, '?');
  if (!p) {
    return NULL;
  }
  const size_t name_length = strlen(name);
  ++p;
  while (*p && *p != '#') {
    if (strncmp(p, name, name_length) == 0 && p[name_length] == '=') {
      const char *begin = p + name_length + 1;
      const size_t length = strcspn(begin, "&#");
      return uri_decode(begin, length);
    }
    while (*p && *p != '&' && *p != '#') {
      ++p;
    }
    if (*p == '&') {
      ++p;
    }
  }
  return NULL;
}

static char *args_decode(const char *src, size_t length) {
  char *out = (char *)malloc(length + 1);
  if (!out) {
    return NULL;
  }
  size_t out_length = 0;
  for (size_t i = 0; i < length; ++i) {
    if (src[i] == '\\') {
      if (i + 1 < length) {
        out[out_length++] = src[++i];
      }
      continue;
    }
    out[out_length++] = src[i];
  }
  out[out_length] = '\0';
  return out;
}

static int args_split(const char *args, char **argv, size_t max_args) {
  if (!argv || max_args == 0) {
    return 0;
  }
  memset(argv, 0, max_args * sizeof(char *));
  if (!args || !args[0]) {
    return 0;
  }
  int argc = 0;
  const char *p = args;
  while (*p) {
    while (*p == ' ') {
      ++p;
    }
    if (!*p) {
      break;
    }
    if ((size_t)argc >= max_args) {
      break;
    }
    const char *start = p;
    while (*p && *p != ' ') {
      if (*p == '\\' && p[1] != '\0') {
        p += 2;
      } else {
        ++p;
      }
    }
    char *token = args_decode(start, (size_t)(p - start));
    if (!token) {
      for (int i = 0; i < argc; ++i) {
        free(argv[i]);
        argv[i] = NULL;
      }
      return 0;
    }
    argv[argc++] = token;
  }
  return argc;
}

static int payload_readuri(int fd, char *uri, size_t size) {
  if (!uri || size == 0) {
    return -1;
  }
  size_t length = 0;
  while (length + 1 < size) {
    char c;
    const ssize_t n = read(fd, &c, 1);
    if (n < 0 && errno == EINTR) {
      continue;
    }
    if (n < 0) {
      return -1;
    }
    if (n == 0 || c == '\n') {
      uri[length] = '\0';
      return 0;
    }
    if (c != '\r') {
      uri[length++] = c;
    }
  }
  uri[size - 1] = '\0';
  return -1;
}

static int path_read(const char *path, uint8_t **content, size_t *content_size) {
  *content = NULL;
  *content_size = 0;
  const int fd = open(path, O_RDONLY);
  if (fd < 0) {
    return -1;
  }
  struct stat info;
  if (fstat(fd, &info) != 0 || info.st_size <= 0) {
    close(fd);
    return -1;
  }
  const size_t size = (size_t)info.st_size;
  uint8_t *buffer = (uint8_t *)elfldr_buf_alloc(size);
  if (!buffer) {
    close(fd);
    return -1;
  }
  size_t offset = 0;
  while (offset < size) {
    const ssize_t n = read(fd, buffer + offset, size - offset);
    if (n < 0 && errno == EINTR) {
      continue;
    }
    if (n <= 0) {
      elfldr_buf_free(buffer, size);
      close(fd);
      return -1;
    }
    offset += (size_t)n;
  }
  close(fd);
  if (elfldr_sanity_check(buffer, size) != 0) {
    elfldr_buf_free(buffer, size);
    errno = ENOEXEC;
    return -1;
  }
  *content = buffer;
  *content_size = size;
  return 0;
}

static pid_t payload_spawn(char *filename, const char *args, uint8_t *payload,
                           size_t payload_size) {
  char *argv[255 + 2] = {0};
  argv[0] = filename;
  args_split(args, argv + 1, 255);
  const pid_t pid = elfldr_spawn(-1, argv, payload, payload_size);
  for (int i = 1; argv[i]; ++i) {
    free(argv[i]);
  }
  return pid;
}

static void on_connection(int fd) {
  char uri[1024] = {0};
  char *filename = NULL;
  char *args = NULL;
  uint8_t *buffer = NULL;
  size_t length = 0;

  (void)setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &(int){1}, sizeof(int));
  struct timeval timeout = {10, 0};
  (void)setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));

  int magic = 0;
  ssize_t peeked;
  do {
    peeked = recv(fd, &magic, sizeof(magic), MSG_PEEK | MSG_WAITALL);
  } while (peeked < 0 && errno == EINTR);
  if (peeked != (ssize_t)sizeof(magic)) {
    send_text(fd, "ERR unknown payload format\n");
    return;
  }

  if (magic == PAYLOAD_MAGIC_ANIKETOS) {
    if (payload_readuri(fd, uri, sizeof(uri)) == 0 &&
        strcmp(uri, ANIKETOS_ELFLDR_PING) == 0) {
      send_text(fd, ANIKETOS_ELFLDR_PONG);
    } else {
      send_text(fd, "ERR unknown onion command\n");
    }
    return;
  }

  if (magic == PAYLOAD_MAGIC_URI_FILE) {
    if (payload_readuri(fd, uri, sizeof(uri)) != 0) {
      send_text(fd, "ERR uri read failed\n");
      return;
    }
    char *path = uri_get_path(uri);
    if (!path || path_read(path, &buffer, &length) != 0) {
      send_text(fd, "ERR uri read failed\n");
      free(path);
      return;
    }
    free(path);
  } else if (magic == PAYLOAD_MAGIC_ELF) {
    if (elfldr_read(fd, &buffer, &length) != 0) {
      send_text(fd, "ERR elf read failed\n");
      return;
    }
  } else {
    send_text(fd, "ERR unsupported payload format\n");
    return;
  }

  filename = uri_get_filename(uri);
  args = uri_get_param(uri, "args");

  set_launch_busy(true);
  const pid_t pid = payload_spawn(
      filename && filename[0] ? filename : (char *)"payload.elf", args,
      buffer, length);
  if (pid > 1) {
    char response[64];
    snprintf(response, sizeof(response), "OK %d\n", (int)pid);
    send_text(fd, response);
  } else {
    send_text(fd, "ERR spawn failed\n");
  }
  set_launch_busy(false);

  free(filename);
  free(args);
  elfldr_buf_free(buffer, length);
}

static int serve_elfldr(uint16_t port) {
  const int server_fd = socket(AF_INET, SOCK_STREAM, 0);
  if (server_fd < 0) {
    return -1;
  }
  const int reuse = 1;
  if (setsockopt(server_fd, SOL_SOCKET, SO_REUSEADDR, &reuse,
                 sizeof(reuse)) < 0) {
    close(server_fd);
    return -1;
  }

  struct sockaddr_in address;
  memset(&address, 0, sizeof(address));
  address.sin_family = AF_INET;
  address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  address.sin_port = htons(port);

  if (bind(server_fd, (struct sockaddr *)&address, sizeof(address)) != 0) {
    const int err = errno;
    close(server_fd);
    return err == EADDRINUSE ? -2 : -1;
  }
  if (listen(server_fd, 8) != 0) {
    close(server_fd);
    return -1;
  }

  write_state_file();

  int result = -1;
  while (1) {
    struct pollfd pfd;
    memset(&pfd, 0, sizeof(pfd));
    pfd.fd = server_fd;
    pfd.events = POLLIN;

    const int ready = poll(&pfd, 1, -1);
    if (ready < 0) {
      if (errno == EINTR) {
        continue;
      }
      break;
    }
    if (pfd.revents & (POLLERR | POLLHUP | POLLNVAL)) {
      break;
    }

    const int client_fd = accept(server_fd, NULL, NULL);
    if (client_fd < 0) {
      if (errno == EINTR) {
        continue;
      }
      break;
    }
    on_connection(client_fd);
    close(client_fd);
  }

  close(server_fd);
  unlink(ANIKETOS_SYSTEM_TMP_ELFLDR_STATE);
  unlink(ANIKETOS_SYSTEM_TMP_ELFLDR_BUSY);
  return result;
}

int main(void) {
  signal(SIGCHLD, SIG_IGN);
  signal(SIGPIPE, SIG_IGN);
  syscall(SYS_thr_set_name, -1, "onion_elfldr.elf");
  unlink(ANIKETOS_SYSTEM_TMP_ELFLDR_BUSY);

  (void)chdir("/");
  if (elfldr_raise_privileges(getpid()) != 0) {
    return -1;
  }
  if (kernel_set_ucred_authid(getpid(), PTRACE_AUTHID) != 0) {
    return -1;
  }

  while (1) {
    const int rc = serve_elfldr(ANIKETOS_ELFLDR_PORT);
    if (rc == -2) {
      return 0;
    }
    sleep(3);
  }
}
