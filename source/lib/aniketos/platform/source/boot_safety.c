#include <aniketos/boot_safety.h>

#include <aniketos/fs.h>
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <stdio.h>
#include <string.h>
#include <sys/file.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

enum { kStateMaxBytes = 384, kPathMax = 1024 };

static const char kPhaseStarting[] = "starting";
static const char kPhaseRunning[] = "running";
static const char kPhaseEnded[] = "ended";

const char *aniketos_boot_level_name(aniketos_boot_level level) {
  switch (level) {
  case ANIKETOS_BOOT_NORMAL:
    return "normal";
  case ANIKETOS_BOOT_SAFE:
    return "safe";
  case ANIKETOS_BOOT_MINIMAL:
    return "minimal";
  case ANIKETOS_BOOT_RECOVERY:
  default:
    return "recovery";
  }
}

static bool path_parent(const char *path, char parent[kPathMax]) {
  const int length = snprintf(parent, kPathMax, "%s", path ? path : "");
  if (length <= 0 || length >= kPathMax)
    return false;
  char *slash = strrchr(parent, '/');
  if (slash && slash != parent)
    *slash = '\0';
  else
    parent[0] = '\0';
  return true;
}

static bool ensure_parent_dir(const char *path) {
  char parent[kPathMax];
  return path_parent(path, parent) && (!parent[0] || mkdir_tree(parent));
}

static int open_lock_file(const char *path, bool create) {
  if (!path || path[0] != '/') {
    errno = EINVAL;
    return -1;
  }
  if (!create)
    return open(path, O_RDWR | O_NOFOLLOW | O_CLOEXEC);
  if (!ensure_parent_dir(path))
    return -1;
  return open(path, O_RDWR | O_CREAT | O_NOFOLLOW | O_CLOEXEC, 0600);
}

static int flock_fd(int fd) {
  for (;;) {
    if (flock(fd, LOCK_EX | LOCK_NB) == 0)
      return fd;
    if (errno == EINTR)
      continue;
    const int error = errno;
    close(fd);
    if (error == EWOULDBLOCK || error == EAGAIN)
      return ANIKETOS_INSTANCE_LOCK_BUSY;
    return ANIKETOS_INSTANCE_LOCK_UNAVAILABLE;
  }
}

static bool flock_is_effective(const char *path) {
  const int probe = open(path, O_RDWR | O_NOFOLLOW | O_CLOEXEC);
  if (probe < 0)
    return true;
  int result;
  do {
    result = flock(probe, LOCK_EX | LOCK_NB);
  } while (result != 0 && errno == EINTR);
  const bool refused =
      result != 0 && (errno == EWOULDBLOCK || errno == EAGAIN);
  close(probe);
  return refused;
}

static int acquire_port_lock(void) {
  const int fd = socket(AF_INET, SOCK_STREAM, 0);
  if (fd < 0)
    return ANIKETOS_INSTANCE_LOCK_UNAVAILABLE;
  struct sockaddr_in address;
  memset(&address, 0, sizeof(address));
  address.sin_family = AF_INET;
  address.sin_port = htons(ANIKETOS_BOOT_LOCK_FALLBACK_PORT);
  address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  if (bind(fd, (const struct sockaddr *)&address, sizeof(address)) == 0)
    return fd;
  const int error = errno;
  close(fd);
  return error == EADDRINUSE ? ANIKETOS_INSTANCE_LOCK_BUSY
                             : ANIKETOS_INSTANCE_LOCK_UNAVAILABLE;
}

int aniketos_instance_lock_acquire(const char *path) {
  const int fd = open_lock_file(path, true);
  if (fd < 0)
    return acquire_port_lock();
  const int held = flock_fd(fd);
  if (held == ANIKETOS_INSTANCE_LOCK_BUSY)
    return held;
  if (held >= 0 && flock_is_effective(path))
    return held;
  const int port = acquire_port_lock();
  if (port >= 0) {
    if (held >= 0)
      close(held);
    return port;
  }
  if (port == ANIKETOS_INSTANCE_LOCK_BUSY && held >= 0) {
    close(held);
    return port;
  }
  return held >= 0 ? held : port;
}

bool aniketos_instance_lock_busy(const char *path) {
  const int fd = open_lock_file(path, false);
  if (fd < 0)
    return false;
  const int held = flock_fd(fd);
  if (held == ANIKETOS_INSTANCE_LOCK_BUSY)
    return true;
  bool busy = false;
  if (held < 0 || !flock_is_effective(path)) {
    const int port = acquire_port_lock();
    busy = port == ANIKETOS_INSTANCE_LOCK_BUSY;
    if (port >= 0)
      close(port);
  }
  if (held >= 0)
    close(held);
  return busy;
}

typedef struct BootState {
  bool present;
  int level;
  bool running;
  bool ended;
  long long began_uptime;
  long long began_time;
  char step[ANIKETOS_BOOT_STEP_MAX];
  long long step_uptime;
} BootState;

static long long number_after_key(const char *text, const char *key) {
  const char *at = strstr(text, key);
  if (!at)
    return -1;
  at += strlen(key);
  if (*at < '0' || *at > '9')
    return -1;
  long long value = 0;
  for (; *at >= '0' && *at <= '9' && value < 100000000000000LL; ++at)
    value = value * 10 + (*at - '0');
  return value;
}

static BootState read_state(const char *path) {
  BootState state = {
      .present = false,
      .level = ANIKETOS_BOOT_NORMAL,
      .running = true,
      .ended = false,
      .began_uptime = -1,
      .began_time = -1,
      .step = "",
      .step_uptime = -1,
  };
  const int fd = open(path, O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
  if (fd < 0)
    return state;
  char text[kStateMaxBytes + 1];
  ssize_t length;
  do {
    length = read(fd, text, kStateMaxBytes);
  } while (length < 0 && errno == EINTR);
  close(fd);
  if (length <= 0)
    return state;
  text[length] = '\0';

  const long long level = number_after_key(text, "level=");
  if (level < 0)
    return state;
  state.present = true;
  state.level = level > ANIKETOS_BOOT_RECOVERY
                    ? ANIKETOS_BOOT_RECOVERY
                    : (int)level;
  state.running = strstr(text, "phase=running") != NULL;
  state.ended = strstr(text, "phase=ended") != NULL;
  state.began_uptime = number_after_key(text, "began_uptime=");
  state.began_time = number_after_key(text, "began_time=");
  const char *step = strstr(text, "\nstep=");
  if (step) {
    step += strlen("\nstep=");
    const size_t step_length = strcspn(step, "\n");
    const size_t copy_length = step_length < sizeof(state.step)
                                   ? step_length
                                   : sizeof(state.step) - 1;
    memcpy(state.step, step, copy_length);
    state.step[copy_length] = '\0';
    state.step_uptime = number_after_key(text, "step_uptime=");
  }
  return state;
}

static long long monotonic_uptime_seconds(void) {
  struct timespec uptime;
  if (clock_gettime(CLOCK_MONOTONIC, &uptime) != 0)
    return -1;
  return (long long)uptime.tv_sec;
}

static void sync_parent_dir(const char *path) {
  char parent[kPathMax];
  if (!path_parent(path, parent) || !parent[0])
    return;
  const int fd = open(parent, O_RDONLY | O_CLOEXEC);
  if (fd < 0)
    return;
  (void)fsync(fd);
  close(fd);
}

static bool store_state(const char *path, int level, const char *phase,
                        long long began_uptime, long long began_time,
                        const char *step, long long step_uptime) {
  char text[kStateMaxBytes];
  int length = snprintf(text, sizeof(text), "level=%d\nphase=%s\n", level, phase);
  if (length <= 0 || (size_t)length >= sizeof(text))
    return false;
  if (began_uptime >= 0) {
    const int appended =
        snprintf(text + length, sizeof(text) - (size_t)length,
                 "began_uptime=%lld\nbegan_time=%lld\n", began_uptime,
                 began_time);
    if (appended < 0 ||
        (size_t)appended >= sizeof(text) - (size_t)length)
      return false;
    length += appended;
  }
  if (step && step[0]) {
    const int appended =
        snprintf(text + length, sizeof(text) - (size_t)length,
                 "step=%s\nstep_uptime=%lld\n", step, step_uptime);
    if (appended < 0 ||
        (size_t)appended >= sizeof(text) - (size_t)length)
      return false;
    length += appended;
  }
  if (!ensure_parent_dir(path) ||
      !write_file_atomic(path, text, (size_t)length))
    return false;
  sync_parent_dir(path);
  return true;
}

static bool path_exists(const char *path) {
  struct stat st;
  return path && lstat(path, &st) == 0;
}

bool aniketos_boot_guard_begin(const char *state_path, const char *session_path,
                               AniketosBootGuard *out) {
  AniketosBootGuard discarded;
  AniketosBootGuard *guard = out ? out : &discarded;
  memset(guard, 0, sizeof(*guard));
  if (!state_path || !session_path)
    return false;

  const BootState previous = read_state(state_path);
  const bool same_session = path_exists(session_path);
  int level = previous.level;
  if (previous.present && previous.ended) {
    guard->previous_ended = true;
  } else if (previous.present && !previous.running) {
    guard->previous_unfinished = true;
    guard->previous_rebooted = !same_session;
    if (!same_session && level < ANIKETOS_BOOT_RECOVERY)
      ++level;
  } else if (previous.present && level > ANIKETOS_BOOT_NORMAL) {
    --level;
  }
  guard->previous = (aniketos_boot_level)previous.level;
  guard->level = (aniketos_boot_level)level;
  guard->previous_began_uptime = previous.began_uptime;
  guard->previous_began_time = previous.began_time;
  snprintf(guard->previous_step, sizeof(guard->previous_step), "%s",
           previous.step);
  guard->previous_step_uptime = previous.step_uptime;

  if (!same_session && ensure_parent_dir(session_path)) {
    const int fd =
        open(session_path, O_WRONLY | O_CREAT | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (fd >= 0)
      close(fd);
  }
  return store_state(state_path, level, kPhaseStarting,
                     monotonic_uptime_seconds(), (long long)time(NULL), NULL,
                     -1);
}

bool aniketos_boot_guard_previous_cut_short(const char *state_path,
                                            const char *session_path) {
  if (!state_path || !session_path)
    return false;
  const BootState state = read_state(state_path);
  return state.present && !state.running && !state.ended &&
         !path_exists(session_path);
}

bool aniketos_boot_guard_mark_step(const char *state_path, const char *step) {
  if (!state_path || !step)
    return false;
  const BootState state = read_state(state_path);
  if (!state.present || state.running || state.ended)
    return true;
  char cleaned[ANIKETOS_BOOT_STEP_MAX];
  size_t length = 0;
  for (; step[length] && length + 1 < sizeof(cleaned); ++length) {
    const char c = step[length];
    const bool plain = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                       (c >= '0' && c <= '9') ||
                       strchr(" ._-+()", c) != NULL;
    cleaned[length] = plain ? c : '_';
  }
  cleaned[length] = '\0';
  return store_state(state_path, state.level, kPhaseStarting,
                     state.began_uptime, state.began_time, cleaned,
                     monotonic_uptime_seconds());
}

bool aniketos_boot_guard_mark_ended(const char *state_path) {
  if (!state_path)
    return false;
  const BootState state = read_state(state_path);
  if (!state.present || state.running || state.ended)
    return true;
  return store_state(state_path, state.level, kPhaseEnded, -1, -1, NULL, -1);
}

bool aniketos_boot_guard_mark_running(const char *state_path) {
  if (!state_path)
    return false;
  const BootState state = read_state(state_path);
  if (state.present && state.running)
    return true;
  return store_state(state_path, state.level, kPhaseRunning, -1, -1, NULL, -1);
}
