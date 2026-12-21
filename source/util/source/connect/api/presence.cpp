#include "api_common.hpp"
#include "connect/api.hpp"
#include "connect/bridge.hpp"
#include "connect/presence.hpp"
#include "remote_apps.hpp"
#include "remote_presence.hpp"

#include <aniketos/version.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <ctime>
#include <fcntl.h>
#include <mutex>
#include <netinet/in.h>
#include <poll.h>
#include <pthread.h>
#include <string>
#include <string_view>
#include <sys/socket.h>
#include <unistd.h>
#include <vector>

extern "C" int sceKernelGetHwModelName(char *name);

namespace web {
namespace {

constexpr uint16_t kPort = 8000;
constexpr size_t kMaxClients = 4;
constexpr int kTickMs = 5000;
constexpr int kTrophyRefreshMs = 15000;
constexpr int kTrophyReplyTimeoutMs = 10000;
constexpr int kHiddenUpdateTimeoutMs = 10000;

#ifdef MSG_NOSIGNAL
constexpr int kSendFlags = MSG_NOSIGNAL | MSG_DONTWAIT;
#else
constexpr int kSendFlags = MSG_DONTWAIT;
#endif

struct PresenceServer {
  std::mutex mutex;
  std::mutex hidden_mutex;
  remote_presence::State state;
  int wake_pipe[2] = {-1, -1};
  std::atomic<bool> enabled{false};
  std::atomic<bool> stop{false};
  pthread_t thread{};
};

PresenceServer presence_server;

std::string presence_snapshot() {
  std::lock_guard<std::mutex> lock(presence_server.mutex);
  return onion_cjson::print_owned(remote_presence::to_json(presence_server.state));
}

void wake_presence_server() {
  std::lock_guard<std::mutex> lock(presence_server.mutex);
  if (presence_server.wake_pipe[1] >= 0)
    (void)write(presence_server.wake_pipe[1], "x", 1);
}

int open_presence_listener() {
  const int fd = socket(AF_INET, SOCK_STREAM, 0);
  if (fd < 0)
    return -1;
  const int one = 1;
  setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
  sockaddr_in address{};
  address.sin_family = AF_INET;
  address.sin_addr.s_addr = htonl(INADDR_ANY);
  address.sin_port = htons(kPort);
  if (bind(fd, reinterpret_cast<sockaddr *>(&address), sizeof(address)) != 0 ||
      listen(fd, static_cast<int>(kMaxClients)) != 0) {
    close(fd);
    return -1;
  }
  return fd;
}

bool send_status_line(int fd, const std::string &line) {
  return send(fd, line.data(), line.size(), kSendFlags) == static_cast<ssize_t>(line.size());
}

std::string current_status_line() {
  std::lock_guard<std::mutex> lock(presence_server.mutex);
  const remote_presence::State &state = presence_server.state;
  const bool minimal = std::string_view(remote_presence::privacy(state)) == "minimal";
  return remote_presence::line(minimal ? std::string() : state.title_id);
}

void refresh_trophies(std::string &read_title, std::chrono::steady_clock::time_point &next_read) {
  std::string title;
  {
    std::lock_guard<std::mutex> lock(presence_server.mutex);
    const remote_presence::State &state = presence_server.state;
    if (std::string_view(remote_presence::privacy(state)) == "full" &&
        remote_apps::valid_title_id(state.title_id))
      title = state.title_id;
  }
  const auto now = std::chrono::steady_clock::now();
  if (title.empty() || (title == read_title && now < next_read) || !bridge_connected())
    return;
  read_title = title;
  next_read = now + std::chrono::milliseconds(kTrophyRefreshMs);
  std::string reply;
  remote_presence::Trophies trophies;
  if (bridge_call("trophies.progress", "{\"title_id\":\"" + title + "\"}", reply,
                  kTrophyReplyTimeoutMs)) {
    api::Json root = api::json(onion_cjson::parse_exact(reply.data(), reply.size()));
    trophies = remote_presence::trophies_from(root.get());
  } else if (reply != "not_found" && reply != "no_user") {
    return;
  }
  {
    std::lock_guard<std::mutex> lock(presence_server.mutex);
    if (presence_server.state.title_id != title || presence_server.state.trophies == trophies)
      return;
    presence_server.state.trophies = trophies;
  }
  sse_broadcast("presence", presence_snapshot());
}

void *presence_server_thread(void *) {
  using Clock = std::chrono::steady_clock;
  std::vector<int> clients;
  int listen_fd = -1;
  Clock::time_point next_poll = Clock::now();
  std::string sent_line;
  std::string trophy_title;
  Clock::time_point next_trophy_read = Clock::now();
  const auto push_all = [&] {
    sent_line = current_status_line();
    clients.erase(std::remove_if(clients.begin(), clients.end(),
                                 [&](int fd) {
                                   if (send_status_line(fd, sent_line))
                                     return false;
                                   close(fd);
                                   return true;
                                 }),
                  clients.end());
  };
  while (!presence_server.stop.load()) {
    if (Clock::now() >= next_poll) {
      presence_seen(api::running_title());
      if (listen_fd < 0)
        listen_fd = open_presence_listener();
      next_poll = Clock::now() + std::chrono::milliseconds(kTickMs);
      push_all();
    }
    refresh_trophies(trophy_title, next_trophy_read);

    std::vector<pollfd> fds{{presence_server.wake_pipe[0], POLLIN, 0}, {listen_fd, POLLIN, 0}};
    for (int fd : clients)
      fds.push_back({fd, POLLIN, 0});
    const auto wait =
        std::chrono::duration_cast<std::chrono::milliseconds>(next_poll - Clock::now());
    if (poll(fds.data(), fds.size(), std::max<int>(0, static_cast<int>(wait.count()))) <= 0)
      continue;
    if (fds[0].revents & POLLIN) {
      char buffer[16];
      while (read(presence_server.wake_pipe[0], buffer, sizeof(buffer)) > 0) {
      }
      if (current_status_line() != sent_line)
        push_all();
    }
    for (size_t i = 2; i < fds.size(); ++i) {
      if (!fds[i].revents)
        continue;
      const int fd = fds[i].fd;
      const auto client = std::find(clients.begin(), clients.end(), fd);
      if (client == clients.end())
        continue;
      char buffer[256];
      if (recv(fd, buffer, sizeof(buffer), MSG_DONTWAIT) <= 0) {
        close(fd);
        clients.erase(client);
      }
    }
    if (listen_fd >= 0 && (fds[1].revents & POLLIN)) {
      const int fd = accept(listen_fd, nullptr, nullptr);
      if (fd < 0)
        continue;
#ifdef SO_NOSIGPIPE
      const int one = 1;
      setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof(one));
#endif
      if (clients.size() >= kMaxClients) {
        close(clients.front());
        clients.erase(clients.begin());
      }
      if (send_status_line(fd, current_status_line()))
        clients.push_back(fd);
      else
        close(fd);
    }
  }
  for (int fd : clients)
    close(fd);
  if (listen_fd >= 0)
    close(listen_fd);
  return nullptr;
}

bool start_presence_server() {
  int fds[2];
  if (pipe(fds) != 0)
    return false;
  (void)fcntl(fds[0], F_SETFL, O_NONBLOCK);
  (void)fcntl(fds[1], F_SETFL, O_NONBLOCK);
  {
    std::lock_guard<std::mutex> lock(presence_server.mutex);
    presence_server.wake_pipe[0] = fds[0];
    presence_server.wake_pipe[1] = fds[1];
  }
  presence_server.stop = false;
  if (pthread_create(&presence_server.thread, nullptr, presence_server_thread, nullptr) == 0)
    return true;
  std::lock_guard<std::mutex> lock(presence_server.mutex);
  close(fds[0]);
  close(fds[1]);
  presence_server.wake_pipe[0] = -1;
  presence_server.wake_pipe[1] = -1;
  return false;
}

void stop_presence_server() {
  presence_server.stop = true;
  wake_presence_server();
  pthread_join(presence_server.thread, nullptr);
  std::lock_guard<std::mutex> lock(presence_server.mutex);
  close(presence_server.wake_pipe[0]);
  close(presence_server.wake_pipe[1]);
  presence_server.wake_pipe[0] = -1;
  presence_server.wake_pipe[1] = -1;
}

void get_presence(Request &, Response &res) {
  presence_seen(api::running_title());
  cJSON *data = nullptr;
  {
    std::lock_guard<std::mutex> lock(presence_server.mutex);
    data = remote_presence::to_json(presence_server.state);
  }
  ok(res, data);
}

}

bool presence_enabled() { return presence_server.enabled.load(); }

void presence_apply(bool enabled, int show, const std::string &hidden) {
  bool privacy_changed = false;
  {
    std::lock_guard<std::mutex> lock(presence_server.mutex);
    remote_presence::State &state = presence_server.state;
    if (state.model.empty()) {
      char hardware[128] = {};
      state.hen_version = ANIKETOSHEN_VERSION;
      state.model =
          remote_presence::model_name(sceKernelGetHwModelName(hardware) == 0 ? hardware : "");
    }
    privacy_changed = state.show != show || state.hidden != hidden;
    state.show = show;
    state.hidden = hidden;
  }
  if (enabled != presence_server.enabled.load()) {
    if (enabled && !start_presence_server())
      return;
    if (!enabled)
      stop_presence_server();
    presence_server.enabled = enabled;
    {
      std::lock_guard<std::mutex> lock(presence_server.mutex);
      presence_server.state.enabled = enabled;
    }
  } else if (!privacy_changed) {
    return;
  }
  sse_broadcast("presence", presence_snapshot());
  wake_presence_server();
}

void presence_seen(const std::string &title_id) {
  {
    std::lock_guard<std::mutex> lock(presence_server.mutex);
    if (title_id == presence_server.state.title_id)
      return;
  }
  remote_apps::Meta meta{};
  const bool known = remote_presence::lookup_id(title_id) && api::title_meta(title_id, &meta);
  {
    std::lock_guard<std::mutex> lock(presence_server.mutex);
    remote_presence::State &state = presence_server.state;
    if (title_id == state.title_id)
      return;
    state.title_id = title_id;
    state.name = known ? meta.title : title_id;
    state.content_id = known ? meta.content_id : "";
    state.version = known ? meta.version : "";
    state.category = known ? meta.category : "";
    state.trophies = {};
    state.platform =
        title_id.empty() ? "" : remote_presence::platform(title_id, known ? &meta : nullptr);
    state.since = time(nullptr);
  }
  sse_broadcast("presence", presence_snapshot());
  wake_presence_server();
}

namespace api {
namespace {

cJSON *hidden_json(const std::string &list) {
  cJSON *data = cJSON_CreateObject();
  cJSON *ids = cJSON_AddArrayToObject(data, "hidden");
  for (const std::string &id : remote_presence::hidden_ids(list))
    cJSON_AddItemToArray(ids, cJSON_CreateString(id.c_str()));
  cJSON_AddNumberToObject(data, "max", static_cast<double>(remote_presence::kMaxHidden));
  return data;
}

void get_hidden(Request &, Response &res) {
  std::string hidden;
  {
    std::lock_guard<std::mutex> lock(presence_server.mutex);
    hidden = presence_server.state.hidden;
  }
  ok(res, hidden_json(hidden));
}

void patch_hidden(Request &req, Response &res) {
  Json body = json_body(req, res);
  if (!body)
    return;
  const std::string id = onion_cjson::string_item(body.get(), "title_id", "");
  const cJSON *hidden = onion_cjson::item(body.get(), "hidden");
  if (!remote_apps::valid_title_id(id) || !cJSON_IsBool(hidden)) {
    fail(res, 400, "invalid_value", "Send {\"title_id\": \"PPSA01234\", \"hidden\": true}.");
    return;
  }
  std::lock_guard<std::mutex> hidden_lock(presence_server.hidden_mutex);
  std::string list;
  {
    std::lock_guard<std::mutex> lock(presence_server.mutex);
    list = presence_server.state.hidden;
  }
  const bool hide = cJSON_IsTrue(hidden);
  if (!remote_presence::set_hidden(&list, id, hide)) {
    fail(res, 409, "full", "At most 20 games can be hidden.");
    return;
  }
  cJSON *args = cJSON_CreateObject();
  cJSON_AddStringToObject(args, "title_id", id.c_str());
  cJSON_AddBoolToObject(args, "hidden", hide);
  cJSON *data = nullptr;
  if (!bridge_json(res, "presence.hidden", args, kHiddenUpdateTimeoutMs, &data))
    return;
  cJSON_Delete(data);
  ok(res, hidden_json(list));
}

}

void register_presence() {
  route(Method::Get, "/api/v1/presence", Authed, get_presence);
  route(Method::Get, "/api/v1/presence/hidden", Authed, get_hidden);
  route(Method::Patch, "/api/v1/presence/hidden", Authed | Mutating, patch_hidden);
}

}
}
