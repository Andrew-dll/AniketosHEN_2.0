#include "api_common.hpp"
#include "connect/api.hpp"

#include <aniketos/ipc_client.hpp>
#include <aniketos/plugin_folder.hpp>

#include <algorithm>
#include <dirent.h>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

namespace web::api {
namespace {

constexpr size_t kMaxFolderItems = 512;

IPC_Client &crit_client() { return IPC_Client::getInstance(false); }

void answer_daemon_failed(Response &res) {
  fail(res, 502, "daemon_failed", "The HEN daemon refused or is not running.");
}

cJSON *plugin_json(const PluginInventoryItem &plugin) {
  cJSON *item = cJSON_CreateObject();
  cJSON_AddStringToObject(item, "id", plugin.plugin_id.c_str());
  cJSON_AddStringToObject(item, "name", plugin.name.c_str());
  cJSON_AddStringToObject(item, "version", plugin.version.c_str());
  cJSON_AddBoolToObject(item, "running", plugin.running);
  cJSON_AddBoolToObject(item, "autostart", plugin.auto_start);
  return item;
}

void list_plugins(Request &, Response &res) {
  std::vector<PluginInventoryItem> plugins;
  if (!crit_client().ListPlugins(plugins)) {
    answer_daemon_failed(res);
    return;
  }
  cJSON *data = cJSON_CreateArray();
  for (const PluginInventoryItem &plugin : plugins)
    cJSON_AddItemToArray(data, plugin_json(plugin));
  ok(res, data);
}

template <typename Op> void run_plugin_op(Request &req, Response &res, Op op) {
  std::string id;
  if (!text_param(req, res, "id", &id))
    return;
  if (!op(id)) {
    answer_daemon_failed(res);
    return;
  }
  changed("plugins");
  list_plugins(req, res);
}

void update_plugin_autostart(Request &req, Response &res) {
  Json body = json_body(req, res);
  if (!body)
    return;
  const cJSON *autostart = onion_cjson::item(body.get(), "autostart");
  if (!cJSON_IsBool(autostart)) {
    fail(res, 400, "invalid_value", "Send {\"autostart\": true|false}.");
    return;
  }
  const bool enabled = cJSON_IsTrue(autostart);
  if (enabled && !require_trusted(req, res))
    return;
  run_plugin_op(req, res, [enabled](const std::string &id) {
    return crit_client().SetPluginAutoStart(id, enabled);
  });
}

cJSON *sprx_json(const SprxInventoryItem &sprx) {
  cJSON *item = cJSON_CreateObject();
  cJSON_AddStringToObject(item, "id", sprx.id.c_str());
  cJSON_AddStringToObject(item, "path", sprx.path.c_str());
  cJSON_AddBoolToObject(item, "enabled", sprx.enabled);
  cJSON_AddBoolToObject(item, "autostart", sprx.auto_start);
  cJSON_AddNumberToObject(item, "priority", sprx.priority);
  cJSON_AddBoolToObject(item, "loaded", sprx.loaded_for_current_target);
  cJSON *titles = cJSON_AddArrayToObject(item, "titles");
  for (const std::string &title : sprx.titles)
    cJSON_AddItemToArray(titles, cJSON_CreateString(title.c_str()));
  cJSON *prefixes = cJSON_AddArrayToObject(item, "prefixes");
  for (const std::string &prefix : sprx.prefixes)
    cJSON_AddItemToArray(prefixes, cJSON_CreateString(prefix.c_str()));
  cJSON_AddStringToObject(item, "source", sprx.source.c_str());
  cJSON_AddStringToObject(item, "error", sprx.error.c_str());
  return item;
}

void list_sprx(Request &, Response &res) {
  std::vector<SprxInventoryItem> entries;
  if (!crit_client().ListSprx(entries)) {
    answer_daemon_failed(res);
    return;
  }
  cJSON *data = cJSON_CreateArray();
  for (const SprxInventoryItem &sprx : entries)
    cJSON_AddItemToArray(data, sprx_json(sprx));
  ok(res, data);
}

const char *kind_name_lower(aniketos::pluginloader::Kind kind) {
  switch (kind) {
  case aniketos::pluginloader::Kind::Sprx: return "sprx";
  case aniketos::pluginloader::Kind::Prx: return "prx";
  case aniketos::pluginloader::Kind::Elf: return "elf";
  }
  return "";
}

struct FolderItem {
  std::string title;
  std::string name;
  std::string kind;
  long long size = 0;
};

void list_plugin_folders(Request &, Response &res) {
  std::vector<FolderItem> items;
  DIR *root = opendir(kPluginFolders);
  if (root) {
    while (const dirent *folder = readdir(root)) {
      const std::string title = folder->d_name;
      if (title != aniketos::pluginloader::kAllFolder &&
          !aniketos::pluginloader::valid_title(title))
        continue;
      const std::string folder_path = std::string(kPluginFolders) + "/" + title;
      DIR *dir = opendir(folder_path.c_str());
      if (!dir)
        continue;
      while (const dirent *file = readdir(dir)) {
        aniketos::pluginloader::Kind kind{};
        struct stat st {};
        const std::string path = folder_path + "/" + file->d_name;
        if (items.size() < kMaxFolderItems &&
            aniketos::pluginloader::plugin_kind(file->d_name, &kind) &&
            stat(path.c_str(), &st) == 0 && S_ISREG(st.st_mode))
          items.push_back({title, file->d_name, kind_name_lower(kind),
                           static_cast<long long>(st.st_size)});
      }
      closedir(dir);
    }
    closedir(root);
  }
  std::sort(items.begin(), items.end(), [](const FolderItem &a, const FolderItem &b) {
    return a.title != b.title ? a.title < b.title : a.name < b.name;
  });
  cJSON *data = cJSON_CreateObject();
  cJSON *list = cJSON_AddArrayToObject(data, "items");
  for (const FolderItem &item : items) {
    cJSON *entry = cJSON_CreateObject();
    cJSON_AddStringToObject(entry, "title", item.title.c_str());
    cJSON_AddStringToObject(entry, "name", item.name.c_str());
    cJSON_AddStringToObject(entry, "kind", item.kind.c_str());
    cJSON_AddNumberToObject(entry, "size", static_cast<double>(item.size));
    cJSON_AddItemToArray(list, entry);
  }
  ok(res, data);
}

void delete_plugin_file(Request &req, Response &res) {
  std::string title;
  std::string name;
  if (!text_param(req, res, "title", &title) || !text_param(req, res, "name", &name, 255))
    return;
  aniketos::pluginloader::Kind kind{};
  if ((title != aniketos::pluginloader::kAllFolder &&
       !aniketos::pluginloader::valid_title(title)) ||
      !aniketos::pluginloader::plugin_kind(name, &kind)) {
    fail(res, 400, "invalid_param", "Not a plugin folder file.");
    return;
  }
  const std::string path = std::string(kPluginFolders) + "/" + title + "/" + name;
  struct stat st {};
  if (lstat(path.c_str(), &st) != 0 || !S_ISREG(st.st_mode)) {
    fail(res, 404, "not_found", "No such plugin file.");
    return;
  }
  if (unlink(path.c_str()) != 0) {
    fail(res, 500, "io", "The file could not be deleted.");
    return;
  }
  changed("sprx");
  list_plugin_folders(req, res);
}

template <typename Op> void run_sprx_op(Request &req, Response &res, Op op) {
  std::string id;
  if (!text_param(req, res, "id", &id, 256))
    return;
  if (!op(id)) {
    answer_daemon_failed(res);
    return;
  }
  changed("sprx");
  list_sprx(req, res);
}

void update_sprx_enabled(Request &req, Response &res) {
  Json body = json_body(req, res);
  if (!body)
    return;
  const cJSON *enabled = onion_cjson::item(body.get(), "enabled");
  if (!cJSON_IsBool(enabled)) {
    fail(res, 400, "invalid_value", "Send {\"enabled\": true|false}.");
    return;
  }
  const bool on = cJSON_IsTrue(enabled);
  if (on && !require_trusted(req, res))
    return;
  run_sprx_op(req, res, [on](const std::string &id) {
    return crit_client().SetSprxEnabled(id, on);
  });
}

}

void register_plugins() {
  constexpr unsigned kDanger = Authed | Mutating | Dangerous;
  route(Method::Get, "/api/v1/plugins", Authed, list_plugins);
  route(Method::Post, "/api/v1/plugins", kDanger | Streamed, upload_plugin);
  route(Method::Post, "/api/v1/plugins/{id}/start", kDanger, [](Request &req, Response &res) {
    run_plugin_op(req, res,
                  [](const std::string &id) { return crit_client().StartPlugin(id); });
  });
  route(Method::Post, "/api/v1/plugins/{id}/stop", kDanger, [](Request &req, Response &res) {
    run_plugin_op(req, res,
                  [](const std::string &id) { return crit_client().StopPlugin(id); });
  });
  route(Method::Post, "/api/v1/plugins/{id}/reload", kDanger, [](Request &req, Response &res) {
    run_plugin_op(req, res,
                  [](const std::string &id) { return crit_client().ReloadPlugin(id); });
  });
  route(Method::Patch, "/api/v1/plugins/{id}", Authed | Mutating, update_plugin_autostart);
  route(Method::Delete, "/api/v1/plugins/{id}", kDanger, [](Request &req, Response &res) {
    run_plugin_op(req, res,
                  [](const std::string &id) { return crit_client().DeletePlugin(id); });
  });

  route(Method::Get, "/api/v1/sprx", Authed, list_sprx);
  route(Method::Post, "/api/v1/sprx", kDanger | Streamed, upload_sprx);
  route(Method::Get, "/api/v1/sprx/folders", Authed, list_plugin_folders);
  route(Method::Delete, "/api/v1/sprx/folders/{title}/{name}", kDanger, delete_plugin_file);
  route(Method::Patch, "/api/v1/sprx/{id}", Authed | Mutating, update_sprx_enabled);
  route(Method::Delete, "/api/v1/sprx/{id}", kDanger, [](Request &req, Response &res) {
    run_sprx_op(req, res, [](const std::string &id) { return crit_client().DeleteSprx(id); });
  });
}

}
