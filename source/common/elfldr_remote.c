#include "elfldr_remote.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <netinet/in.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <unistd.h>

#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0x20000
#endif

#ifndef ELFLDR_CONNECT_TIMEOUT_MS
#define ELFLDR_CONNECT_TIMEOUT_MS 2000
#endif

static int connect_port(uint16_t port) {
  const int fd = socket(AF_INET, SOCK_STREAM, 0);
  if (fd < 0)
    return -1;

  struct sockaddr_in addr;
  memset(&addr, 0, sizeof(addr));
  addr.sin_family = AF_INET;
  addr.sin_port = htons(port);
  addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);

  const int flags = fcntl(fd, F_GETFL, 0);
  if (flags < 0 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) != 0) {
    close(fd);
    return -1;
  }

  const int rc = connect(fd, (struct sockaddr *)&addr, sizeof(addr));
  if (rc < 0 && errno != EINPROGRESS) {
    close(fd);
    return -1;
  }
  if (rc != 0) {
    struct pollfd pfd;
    memset(&pfd, 0, sizeof(pfd));
    pfd.fd = fd;
    pfd.events = POLLOUT;
    int ready;
    do {
      ready = poll(&pfd, 1, ELFLDR_CONNECT_TIMEOUT_MS);
    } while (ready < 0 && errno == EINTR);
    if (ready <= 0) {
      close(fd);
      return -1;
    }
    int err = 0;
    socklen_t len = sizeof(err);
    if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &len) < 0 || err != 0) {
      close(fd);
      return -1;
    }
  }

  if (fcntl(fd, F_SETFL, flags) != 0) {
    close(fd);
    return -1;
  }
  return fd;
}

static bool send_all(int fd, const void *buf, size_t size) {
  const uint8_t *bytes = (const uint8_t *)buf;
  size_t sent = 0;
  while (sent < size) {
    const ssize_t n = send(fd, bytes + sent, size - sent, MSG_NOSIGNAL);
    if (n < 0 && errno == EINTR)
      continue;
    if (n <= 0)
      return false;
    sent += (size_t)n;
  }
  return true;
}

static ssize_t recv_line(int fd, char *buf, size_t capacity) {
  size_t used = 0;
  while (used + 1 < capacity) {
    const ssize_t n = recv(fd, buf + used, capacity - 1 - used, 0);
    if (n < 0 && errno == EINTR)
      continue;
    if (n <= 0)
      return -1;
    used += (size_t)n;
    if (memchr(buf, '\n', used) != NULL) {
      buf[used] = '\0';
      return (ssize_t)used;
    }
  }
  return -1;
}

bool elfldr_remote_available_on(uint16_t port) {
  const int fd = connect_port(port);
  if (fd < 0)
    return false;
  close(fd);
  return true;
}

bool elfldr_remote_aniketos_available(void) {
  const int fd = connect_port(ANIKETOS_ELFLDR_PORT);
  if (fd < 0)
    return false;

  struct timeval timeout;
  timeout.tv_sec = 2;
  timeout.tv_usec = 0;
  (void)setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));

  const char ping[] = ANIKETOS_ELFLDR_PING "\n";
  if (!send_all(fd, ping, sizeof(ping) - 1)) {
    close(fd);
    return false;
  }

  char response[64];
  const ssize_t length = recv_line(fd, response, sizeof(response));
  close(fd);

  const size_t expected = strlen(ANIKETOS_ELFLDR_PONG);
  return length >= 0 && (size_t)length == expected &&
         memcmp(response, ANIKETOS_ELFLDR_PONG, expected) == 0;
}

bool elfldr_remote_available(void) {
  return elfldr_remote_available_on(ELFLDR_REMOTE_PORT);
}

bool elfldr_remote_send_bytes_to(uint16_t port, const uint8_t *elf,
                                 size_t size) {
  if (!elf || size < 4)
    return false;

  const int fd = connect_port(port);
  if (fd < 0)
    return false;

  const bool sent = send_all(fd, elf, size);
  close(fd);
  return sent;
}

static bool uri_encode(const char *input, char *out, size_t out_size,
                       bool slash_safe) {
  static const char kHex[] = "0123456789ABCDEF";
  if (!input || !out || out_size == 0)
    return false;
  size_t used = 0;
  for (const unsigned char *p = (const unsigned char *)input; *p; ++p) {
    const bool safe = (*p >= 'a' && *p <= 'z') ||
                      (*p >= 'A' && *p <= 'Z') ||
                      (*p >= '0' && *p <= '9') || *p == '-' || *p == '_' ||
                      *p == '.' || *p == '~' || (slash_safe && *p == '/');
    const size_t needed = safe ? 1 : 3;
    if (used + needed >= out_size)
      return false;
    if (safe) {
      out[used++] = (char)*p;
    } else {
      out[used++] = '%';
      out[used++] = kHex[*p >> 4];
      out[used++] = kHex[*p & 0x0f];
    }
  }
  out[used] = '\0';
  return true;
}

static int send_file_uri(uint16_t port, const char *abs_path,
                         const char *args) {
  if (!abs_path || abs_path[0] != '/')
    return -1;

  char encoded_path[1024];
  if (!uri_encode(abs_path, encoded_path, sizeof(encoded_path), true))
    return -1;

  char line[1280];
  int length;
  if (args && args[0]) {
    char encoded_args[768];
    if (!uri_encode(args, encoded_args, sizeof(encoded_args), false))
      return -1;
    length = snprintf(line, sizeof(line), "file:%s?args=%s\n", encoded_path,
                      encoded_args);
  } else {
    length = snprintf(line, sizeof(line), "file:%s\n", encoded_path);
  }
  if (length <= 0 || (size_t)length >= sizeof(line))
    return -1;

  const int fd = connect_port(port);
  if (fd < 0)
    return -1;

  if (!send_all(fd, line, (size_t)length)) {
    close(fd);
    return -1;
  }
  return fd;
}

static pid_t read_pid_response(int fd) {
  char response[64];
  struct timeval timeout;
  timeout.tv_sec = 120;
  timeout.tv_usec = 0;
  (void)setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));

  if (recv_line(fd, response, sizeof(response)) < 0 ||
      strncmp(response, "OK ", 3) != 0)
    return -1;

  char *end = NULL;
  errno = 0;
  const long pid = strtol(response + 3, &end, 10);
  if (errno != 0 || end == response + 3 || pid <= 1 || pid > INT_MAX ||
      *end != '\n' || end[1] != '\0')
    return -1;
  return (pid_t)pid;
}

static void mkdir_parent(const char *abs_path) {
  char parent[512];
  const int length = snprintf(parent, sizeof(parent), "%s", abs_path);
  if (length <= 0 || (size_t)length >= sizeof(parent))
    return;
  char *slash = strrchr(parent, '/');
  if (!slash || slash == parent)
    return;
  *slash = '\0';
  (void)mkdir(parent, 0777);
}

pid_t elfldr_remote_aniketos_launch_file_get_pid(const char *abs_path,
                                                 const char *args) {
  const int fd = send_file_uri(ANIKETOS_ELFLDR_PORT, abs_path, args);
  if (fd < 0)
    return -1;

  const pid_t pid = read_pid_response(fd);
  close(fd);
  return pid;
}

pid_t elfldr_remote_aniketos_write_and_launch_get_pid_with_args(
    const char *abs_path, const uint8_t *elf, size_t size, const char *args) {
  if (!abs_path || abs_path[0] != '/' || !elf || size < 4)
    return -1;

  mkdir_parent(abs_path);

  const int out = open(abs_path, O_WRONLY | O_CREAT | O_TRUNC, 0777);
  if (out < 0)
    return -1;

  size_t offset = 0;
  while (offset < size) {
    const ssize_t written = write(out, elf + offset, size - offset);
    if (written < 0 && errno == EINTR)
      continue;
    if (written <= 0) {
      close(out);
      return -1;
    }
    offset += (size_t)written;
  }
  close(out);

  return elfldr_remote_aniketos_launch_file_get_pid(abs_path, args);
}

pid_t elfldr_remote_aniketos_write_and_launch_get_pid(const char *abs_path,
                                                      const uint8_t *elf,
                                                      size_t size) {
  return elfldr_remote_aniketos_write_and_launch_get_pid_with_args(
      abs_path, elf, size, NULL);
}
