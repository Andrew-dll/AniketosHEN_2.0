/*
Copyright (C) 2026 ItsJokerZz

This program is free software; you can redistribute it and/or modify it
under the terms of the GNU General Public License as published by the
Free Software Foundation; either version 3, or (at your option) any
later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program; see the file COPYING. If not, see
<http://www.gnu.org/licenses/>.
*/

#include "aniketos_backend/aniketos_backend_compat.hpp"
#include "aniketos_backend/aniketos_package.hpp"
#include "aniketos_backend/aniketos_package_types.hpp"

#include <aniketos/ucred.h>
#include <ps5/kernel.h>

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <unistd.h>

namespace aniketos::daemon::backend {

constexpr uintptr_t kShellcoreAuthId = 0x3800000000000010;
constexpr uint64_t kBytesPerMiB = 1048576ull;
constexpr uint64_t kIncompleteSlack = 16ull << 20;

struct ScopedAuthId {
  uintptr_t previous_auth_id = 0;

  ScopedAuthId()
      : previous_auth_id(set_proc_authid(getpid(), kShellcoreAuthId)) {}

  ScopedAuthId(const ScopedAuthId &) = delete;
  ScopedAuthId &operator=(const ScopedAuthId &) = delete;

  ~ScopedAuthId() {
    if (previous_auth_id)
      set_proc_authid(getpid(), previous_auth_id);
  }
};

static intptr_t appinst_symbol_address(const char *symbol) {
  uint32_t handle = 0;

  if (kernel_dynlib_handle(getpid(), "libSceAppInstUtil.sprx", &handle) ||
      !handle)
    return 0;

  return kernel_dynlib_dlsym(getpid(), handle, symbol);
}

template <typename Function>
static bool resolve_appinst_symbol(int module_handle, const char *name,
                                   Function &function) {
  void *address = reinterpret_cast<void *>(appinst_symbol_address(name));

  if (!address)
    sceKernelDlsym(module_handle, name, &address);

  function = reinterpret_cast<Function>(address);

  return function != nullptr;
}

static decltype(&sceAppInstUtilInitialize) appinst_initialize = nullptr;
static decltype(&sceAppInstUtilInstallByPackage) appinst_install_by_package =
    nullptr;
static decltype(&sceAppInstUtilGetInstallStatus) appinst_get_status = nullptr;
static decltype(&sceAppInstUtilPauseInstall) appinst_pause = nullptr;
static decltype(&sceAppInstUtilResumeInstall) appinst_resume = nullptr;
static decltype(&sceAppInstUtilCancelInstall) appinst_cancel = nullptr;
static bool appinst_initialized = false;
static uint32_t appinst_init_error = 0;
static std::string appinst_init_detail;

static bool is_conflict_error(uint32_t code) {
  return code == 0x80990088 || code == 0x80990015;
}

static const char *error_hint(uint32_t code) {
  if (is_conflict_error(code))
    return "Conflicts with installed title";

  if ((code & 0xFFFF0000) == 0x80B20000)
    return "Source could not be read - it must stay mounted and readable for "
           "the whole install (try copying it to internal storage)";

  return nullptr;
}

static bool initialize_appinst() {
  if (appinst_initialized)
    return true;

  const int module_handle = sceKernelLoadStartModule(
      "/system/common/lib/libSceAppInstUtil.sprx", 0, 0, 0, 0, 0);

  if (module_handle < 0) {
    appinst_init_error = static_cast<uint32_t>(module_handle);
    appinst_init_detail = "libSceAppInstUtil load failed";
    return false;
  }

  resolve_appinst_symbol(module_handle, "sceAppInstUtilInitialize",
                         appinst_initialize);
  resolve_appinst_symbol(module_handle, "sceAppInstUtilInstallByPackage",
                         appinst_install_by_package);
  resolve_appinst_symbol(module_handle, "sceAppInstUtilGetInstallStatus",
                         appinst_get_status);

  if (!appinst_initialize || !appinst_install_by_package ||
      !appinst_get_status) {
    appinst_init_error = 0xFFFFFFFFu;
    appinst_init_detail = "required AppInstUtil export missing";
    return false;
  }

  const int init_result = appinst_initialize();
  if (init_result) {
    appinst_init_error = static_cast<uint32_t>(init_result);
    appinst_init_detail = "sceAppInstUtilInitialize failed";
    return false;
  }

  resolve_appinst_symbol(module_handle, "sceAppInstUtilPauseInstall",
                         appinst_pause);
  resolve_appinst_symbol(module_handle, "sceAppInstUtilResumeInstall",
                         appinst_resume);
  resolve_appinst_symbol(module_handle, "sceAppInstUtilCancelInstall",
                         appinst_cancel);

  appinst_initialized = true;
  appinst_init_error = 0;
  appinst_init_detail.clear();

  return true;
}

static int start_appinst_install(const std::string &uri,
                                 const std::string &content_name,
                                 std::string &content_id_out) {
  if (!initialize_appinst())
    return static_cast<int>(appinst_init_error ? appinst_init_error
                                               : 0xFFFFFFFFu);

  SceAppInstallMetaInfo metadata{};
  metadata.uri = uri.c_str();
  metadata.ex_uri = "";
  metadata.playgo_scenario_id = "";
  metadata.content_id = "";
  metadata.content_name = content_name.c_str();
  metadata.icon_url = "";

  SceAppInstallPlayGoInfo playgo{};
  SceAppInstallPkgInfo package_info{};
  int install_result = 0;

  {
    ScopedAuthId auth;
    install_result =
        appinst_install_by_package(&metadata, &package_info, &playgo);
  }

  if (install_result)
    return install_result;

  package_info.content_id[SCE_APP_INSTALL_CONTENT_ID_SIZE - 1] = '\0';
  content_id_out = package_info.content_id;

  return 0;
}

static int query_appinst_status(const std::string &content_id,
                                std::string &status_out, double *pct,
                                std::string *err) {
  SceAppInstallStatusInstalled install_status{};
  int query_result = 0;

  {
    ScopedAuthId auth;
    query_result = appinst_get_status(content_id.c_str(), &install_status);
  }

  if (query_result)
    return query_result;

  install_status.status[sizeof(install_status.status) - 1] = '\0';
  status_out = install_status.status;

  if (install_status.total_size)
    *pct = static_cast<double>(install_status.downloaded_size) /
           static_cast<double>(install_status.total_size) * 100.0;

  if (install_status.error_info.error_code) {
    auto &error_info = install_status.error_info;
    const uint32_t error_code = static_cast<uint32_t>(error_info.error_code);
    error_info.description[sizeof(error_info.description) - 1] = '\0';

    const char *hint = error_hint(error_code);
    char message[220];

    if (hint)
      snprintf(message, sizeof(message), "%s (0x%08X)", hint, error_code);
    else if (error_info.description[0])
      snprintf(message, sizeof(message), "0x%08X: %s", error_code,
               error_info.description);
    else
      snprintf(message, sizeof(message), "Error 0x%08X", error_code);

    *err = message;

    return 0;
  }

  if (!strcmp(install_status.status, "error"))
    *err = "Install error";

  return 0;
}

static uint64_t parse_pub_value(const std::string &pub, const char *key,
                                bool *found) {
  if (found)
    *found = false;

  const size_t key_length = strlen(key);

  for (size_t pos = 0; pos < pub.size();) {
    const size_t comma = pub.find(',', pos);
    const size_t field_end = comma == std::string::npos ? pub.size() : comma;
    const size_t equals = pub.find('=', pos);

    if (equals != std::string::npos && equals < field_end &&
        equals - pos == key_length &&
        pub.compare(pos, key_length, key) == 0) {
      if (found)
        *found = true;

      return strtoull(pub.c_str() + equals + 1, nullptr, 10);
    }

    if (comma == std::string::npos)
      break;

    pos = comma + 1;
  }

  return 0;
}

static uint64_t declared_package_size(const std::string &path) {
  const std::string pub = sfo_text(read_package_sfo(path), "PUBTOOLINFO");
  bool found = false;
  const uint64_t base_mib = parse_pub_value(pub, "img0_l0_size", &found);

  if (!found)
    return 0;

  const uint64_t extra_mib = parse_pub_value(pub, "img0_l1_size", nullptr);

  return (base_mib + extra_mib) * kBytesPerMiB;
}

bool run_install(int id, const std::string &target, const std::string &label) {
  const bool remote = remote_target(target);

  if (!remote) {
    const uint64_t declared = declared_package_size(target);
    const size_t actual = fsize(target.c_str());

    if (declared && actual != static_cast<size_t>(-1) &&
        static_cast<uint64_t>(actual) + kIncompleteSlack < declared) {
      char message[224];

      snprintf(message, sizeof(message),
               "Incomplete package: %llu MiB present, %llu MiB expected "
               "(%llu MiB missing) - the download did not finish",
               static_cast<unsigned long long>(
                   static_cast<uint64_t>(actual) >> 20),
               static_cast<unsigned long long>(declared >> 20),
               static_cast<unsigned long long>(
                   (declared - static_cast<uint64_t>(actual)) >> 20));

      set_state(id, QState::Error, message);
      notify("Incomplete package: %s", label.c_str());

      return false;
    }
  }

  std::string content_id;
  const int install_result = start_appinst_install(
      remote ? package_url(target) : target, label, content_id);

  if (install_result) {
    std::string message =
        is_conflict_error(static_cast<uint32_t>(install_result))
            ? "Conflicts with installed title"
            : "Install failed to start";
    if (!appinst_init_detail.empty())
      message = appinst_init_detail + " (0x" +
                [&] {
                  char code[16];
                  std::snprintf(code, sizeof(code), "%08X",
                                appinst_init_error);
                  return std::string(code);
                }() +
                ")";
    set_state(id, QState::Error, message);
    notify("Install failed: %s (0x%08X)", label.c_str(),
           static_cast<uint32_t>(install_result));

    return false;
  }

  constexpr int kMaxStatusMisses = 15;
  constexpr int kPreexistingIdleLimit = 15;
  constexpr int kInstallIdleLimit = 60;

  double last_pct = 0;
  int misses = 0;
  bool preexisting = false;
  bool engaged = false;
  bool left_playable = false;
  bool first_poll = true;
  double first_pct = 0;
  int idle_polls = 0;

  while (item_exists(id) && !stopping) {
    bool cancel_requested = false;
    bool pause_requested = false;

    item_requests(id, &cancel_requested, &pause_requested);

    if (cancel_requested) {
      int cancel_result = -1;
      if (appinst_cancel) {
        ScopedAuthId auth;
        cancel_result = appinst_cancel(content_id.c_str());
      }
      if (cancel_result == 0) {
        remove_item(id);
      } else {
        clear_cancel_request(id);
        char message[160];
        if (appinst_cancel)
          std::snprintf(message, sizeof(message),
                        "Could not cancel on the console (0x%08X); stop it "
                        "from Downloads",
                        static_cast<uint32_t>(cancel_result));
        else
          std::snprintf(message, sizeof(message),
                        "Cancel is not available; stop it from Downloads");
        set_state(id, QState::Error, message);
        notify("Cancel failed: %s (0x%08X)", label.c_str(),
               static_cast<uint32_t>(cancel_result));
      }

      break;
    }

    if (pause_requested) {
      const bool can_pause = appinst_pause && appinst_resume;

      if (can_pause) {
        ScopedAuthId auth;
        appinst_pause(content_id.c_str());
      }

      set_state(id, QState::Paused,
                can_pause ? "" : "Paused (console keeps downloading)");

      if (!wait_while_paused(id))
        continue;

      if (can_pause) {
        ScopedAuthId auth;
        appinst_resume(content_id.c_str());
      }

      set_state(id, QState::Installing);
      continue;
    }

    double pct = last_pct;
    std::string status;
    std::string error;

    const int status_result =
        query_appinst_status(content_id, status, &pct, &error);

    if (status_result) {
      if (++misses >= kMaxStatusMisses) {
        set_state(id, QState::Error, "Lost track of install");
        notify("Install failed: %s (0x%08X)", label.c_str(),
               static_cast<uint32_t>(status_result));

        break;
      }

      sleep(1);
      continue;
    }

    misses = 0;

    if (!error.empty()) {
      set_state(id, QState::Error, error);
      notify("Install failed: %s: %s", label.c_str(), error.c_str());

      break;
    }

    if (first_poll) {
      first_poll = false;
      preexisting = status == "playable";
      first_pct = pct;
    }

    if (status == "transferring" || status == "promoting" ||
        pct > first_pct + 0.01)
      engaged = true;

    if (!engaged &&
        ++idle_polls >
            (preexisting ? kPreexistingIdleLimit : kInstallIdleLimit)) {
      if (preexisting) {
        set_state(id, QState::Done,
                  "Handed to console - watch Downloads for progress");

        break;
      }

      set_state(id, QState::Error, "No install progress reported");
      notify("No install progress reported for %s", label.c_str());

      break;
    }

    if (status != "playable")
      left_playable = true;

    last_pct = pct;
    set_pct(id, pct);

    if (status == "playable" &&
        (!preexisting || (engaged && (left_playable || pct >= 99.99)))) {
      set_state(id, QState::Done);

      return true;
    }

    sleep(1);
  }

  return false;
}

}
