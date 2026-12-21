#include "remote_internal.hpp"

#include "account_activator.h"
#include "aniketos_shell/hardware/telemetry.hpp"
#include "aniketos_shell/home/home_particles.hpp"
#include "aniketos_shell/home/home_video.hpp"
#include "aniketos_shell/home/particle_sim.hpp"
#include "aniketos_shell/shell_menu/shell_menu.hpp"
#include "aniketos_shell/system_ui/account_avatar.hpp"
#include "aniketos_theme/customization.hpp"
#include "aniketos_ui/small_file.hpp"
#include "onion_cjson.hpp"

#include <cstdio>
#include <string>

namespace RemoteBridge::detail {
namespace {

bool look_op(const std::string &, std::string &result, std::string &) {
  cJSON *out = cJSON_CreateObject();
  bool video = false;
  const std::string file = HomeVideo::Shown(&video);
  cJSON *background = cJSON_AddObjectToObject(out, "background");
  cJSON_AddStringToObject(background, "kind",
                          file.empty() ? "none"
                                       : (video ? "video" : "picture"));
  cJSON_AddStringToObject(background, "path", file.c_str());

  cJSON *particles = cJSON_AddObjectToObject(out, "particles");
  const int style = HomeParticles::Style();
  const ParticleSim::Preset *preset =
      style > 0 ? &ParticleSim::PresetAt(style - 1) : nullptr;
  cJSON_AddBoolToObject(particles, "enabled",
                        AniketosTheme::CustomizationOn() &&
                            g_settings.home_particles_enabled);
  cJSON_AddNumberToObject(particles, "style", style);
  cJSON_AddStringToObject(particles, "key",
                          preset ? preset->key : "pictures");
  cJSON_AddNumberToObject(particles, "count", HomeParticles::Count());
  cJSON_AddNumberToObject(particles, "hue", g_settings.home_particles_hue);
  cJSON_AddNumberToObject(particles, "speed", g_settings.home_particles_speed);
  cJSON *colors = cJSON_AddArrayToObject(particles, "colors");
  if (preset) {
    for (const ParticleSim::Layer &layer : preset->layers) {
      for (uint32_t rgb : layer.colors) {
        if (layer.share <= 0 || !rgb)
          break;
        char hex[8];
        std::snprintf(hex, sizeof(hex), "#%06x",
                      ParticleSim::ShiftHue(rgb, g_settings.home_particles_hue) &
                          0xffffffu);
        cJSON_AddItemToArray(colors, cJSON_CreateString(hex));
      }
    }
    static int cached_style = -1;
    static std::string cached_preset;
    if (cached_style != style) {
      cached_preset = ParticleSim::PresetJson(*preset);
      cached_style = style;
    }
    cJSON_AddRawToObject(particles, "preset", cached_preset.c_str());
  }
  cJSON *textures = cJSON_AddArrayToObject(particles, "textures");
  for (const std::string &path : HomeParticles::Textures(style))
    cJSON_AddItemToArray(textures, cJSON_CreateString(path.c_str()));
  result = onion_cjson::print_owned(out);
  return true;
}

bool account_op(const std::string &, std::string &result, std::string &) {
  cJSON *out = cJSON_CreateObject();
  int user = -1;
  char name[100] = {};
  if (sceUserServiceGetForegroundUser(&user) != 0 || user <= 0 ||
      sceUserServiceGetUserName(user, name, sizeof(name)) != 0)
    name[0] = '\0';
  cJSON_AddStringToObject(out, "name", name);
  const AniketosShell::Telemetry::Snapshot snapshot =
      AniketosShell::Telemetry::GetSnapshot();
  cJSON_AddStringToObject(out, "system_name",
                          snapshot.system_name_valid
                              ? snapshot.system_name.c_str()
                              : "");
  const std::string chosen = AccountAvatar::ChosenFile();
  const std::string system = AccountAvatar::SystemPicture();
  cJSON_AddStringToObject(out, "avatar",
                          chosen.empty() ? system.c_str() : chosen.c_str());
  cJSON_AddStringToObject(out, "system_avatar", system.c_str());
  cJSON_AddBoolToObject(out, "custom", !chosen.empty());
  result = onion_cjson::print_owned(out);
  return true;
}

bool avatars_op(const std::string &, std::string &result, std::string &) {
  cJSON *out = cJSON_CreateObject();
  cJSON_AddStringToObject(out, "chosen", AccountAvatar::ChosenFile().c_str());
  cJSON_AddStringToObject(out, "system", AccountAvatar::SystemPicture().c_str());
  cJSON *files = cJSON_AddArrayToObject(out, "files");
  for (const std::string &path : AccountAvatar::Files(true))
    cJSON_AddItemToArray(files, cJSON_CreateString(path.c_str()));
  result = onion_cjson::print_owned(out);
  return true;
}

bool set_avatar_op(const std::string &args_json, std::string &result,
                   std::string &error_code) {
  onion_cjson::Root args(args_json);
  const cJSON *name = cJSON_GetObjectItemCaseSensitive(args.get(), "name");
  if (!cJSON_IsString(name)) {
    error_code = "bad_request";
    return false;
  }
  std::string file;
  if (name->valuestring[0]) {
    for (const std::string &path : AccountAvatar::Files(true)) {
      if (AniketosUI::FileName(path) == name->valuestring) {
        file = path;
        break;
      }
    }
    if (file.empty()) {
      error_code = "not_found";
      return false;
    }
  }
  const bool trusted =
      cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(args.get(), "trusted"));
  if (!AniketosShell::ShellMenu::RemoteAccountAvatar(file, trusted, error_code))
    return false;
  remote_emit("changed", "{\"domain\":\"shellmenu\",\"page\":\"home_avatar\"}");
  result = "{}";
  return true;
}

std::string look_signature() {
  bool video = false;
  const std::string file = HomeVideo::Shown(&video);
  char numbers[96];
  std::snprintf(numbers, sizeof(numbers), "|%d|%d|%d|%d|%d|%d|%d",
                video ? 1 : 0,
                AniketosTheme::CustomizationOn() &&
                    g_settings.home_particles_enabled,
                HomeParticles::Style(), HomeParticles::Count(),
                g_settings.home_particles_hue, g_settings.home_particles_speed,
                AniketosTheme::CustomizationOn() ? 1 : 0);
  return file + numbers;
}

std::string account_signature() {
  int user = -1;
  (void)sceUserServiceGetForegroundUser(&user);
  return std::to_string(user) + "|" + AccountAvatar::ChosenFile();
}

struct Watch {
  uint64_t frames = 0;
  std::string look;
  std::string account;
};

Watch watch;

}

void look_register() {
  remote_register("look.get", look_op, true);
  remote_register("account.get", account_op, true);
  remote_register("account.avatars", avatars_op, true);
  remote_register("account.set_avatar", set_avatar_op, true);
}

void look_remote_tick() {
  if (++watch.frames % 30 != 0)
    return;
  std::string look = look_signature();
  std::string account = account_signature();
  if (watch.frames > 30 && look != watch.look)
    remote_emit("look", "{}");
  if (watch.frames > 30 && account != watch.account)
    remote_emit("account", "{}");
  watch.look = std::move(look);
  watch.account = std::move(account);
}

}
