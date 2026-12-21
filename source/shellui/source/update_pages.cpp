#include "update_pages.hpp"

#include "ps5_settings_ui.hpp"
#include "settings_page_refresh.hpp"
#include "shellui_state.hpp"
#include "toolbox_i18n.hpp"
#include "update_card.hpp"

#include <aniketos/distribution.h>
#include <aniketos/payload_catalog_policy.hpp>
#include <aniketos/update_manifest.hpp>
#include <aniketos/update_store.hpp>

#include <onion_cjson.hpp>

#include <cstdint>
#include <cstdio>
#include <string>
#include <string_view>
#include <sys/stat.h>

namespace {

constexpr const char *kIconDownload =
    ANIKETOS_DIST_USER_DATA_ROOT "/assets/icon_xml_download.png";

std::string alias_data(std::string_view path) {
  constexpr std::string_view kData = "/data/";
  constexpr std::string_view kUser = "/user/data/";
  if (path.starts_with(kData))
    return std::string(kUser) + std::string(path.substr(kData.size()));
  return std::string(path);
}

bool read_update_text(const std::string &path, std::string *out,
                      std::size_t maximum) {
  if (aniketos::update::read_text_limited(path, out, maximum))
    return true;
  return aniketos::update::read_text_limited(alias_data(path), out, maximum);
}

std::string_view selected_channel() {
  return aniketos::update::kStableChannel;
}

bool load_cached_manifest(std::string_view channel,
                          aniketos::update::Manifest *manifest) {
  std::string body;
  if (!read_update_text(aniketos::update::manifest_cache_path(channel), &body,
                        aniketos::update::kMaxManifestBytes))
    return false;
  const aniketos::update::ParseResult parsed =
      aniketos::update::parse_manifest(body);
  if (!parsed.ok || parsed.manifest.channel != channel)
    return false;
  *manifest = parsed.manifest;
  return true;
}

bool read_ready_version(std::string *version) {
  std::string body;
  if (!read_update_text(aniketos::update::kUpdateReadyPath, &body,
                        static_cast<std::size_t>(64 * 1024))) {
    const std::string elf = aniketos::update::kUpdateElfPath;
    struct stat st {};
    return stat(elf.c_str(), &st) == 0 && S_ISREG(st.st_mode) &&
           st.st_size > 0;
  }
  onion_cjson::Root root(body);
  if (!root || !cJSON_IsObject(root.get()))
    return false;
  const char *ready_version =
      onion_cjson::string_item(root.get(), "version", "");
  const char *sha256 = onion_cjson::string_item(root.get(), "sha256", "");
  long long size = 0;
  if (!ready_version[0] || !sha256[0] ||
      !aniketos::update::parse_integer_item(root.get(), "size", &size) ||
      size <= 0 ||
      static_cast<std::uint64_t>(size) > aniketos::update::kMaxUpdateBytes)
    return false;
  *version = ready_version;
  return true;
}

std::string read_rejected_version() {
  std::string body;
  if (!read_update_text(aniketos::update::kUpdateRejectedPath, &body,
                        static_cast<std::size_t>(64 * 1024)))
    return {};
  onion_cjson::Root root(body);
  if (!root || !cJSON_IsObject(root.get()))
    return {};
  return onion_cjson::string_item(root.get(), "version", "");
}

std::string format_size(std::uint64_t size) {
  char text[32] = {};
  const double megabytes = static_cast<double>(size) / (1024.0 * 1024.0);
  std::snprintf(text, sizeof(text), "%.1f MB", megabytes);
  return text;
}

bool hen_update_model(ps5ui::Node &model) {
  ps5ui::Page page("id_hen_update", toolbox_i18n::tr("hen_update.entry"));
  const std::string_view channel = selected_channel();
  const std::string installed = aniketos::update::installed_version();
  const bool development = aniketos::update::development_version(installed);
  aniketos::update::Manifest manifest;
  const bool have_manifest = load_cached_manifest(channel, &manifest);
  const bool newer =
      have_manifest && !development &&
      aniketos::update::manifest_newer(installed, manifest);
  std::string ready_version;
  bool have_ready = read_ready_version(&ready_version);
  if (have_ready && !development && !ready_version.empty() &&
      aniketos::payload_catalog::compare_versions(ready_version, "", installed,
                                               "") < 0)
    have_ready = false;
  const bool ready_running =
      have_ready && !development && !ready_version.empty() &&
      ready_version == installed;
  const bool ready_pending = have_ready && !ready_running;
  const std::string rejected =
      have_ready ? std::string{} : read_rejected_version();

  page.user_custom(kUpdateCardId, "440");
  if (!rejected.empty()) {
    page.label("id_update_rejected",
               toolbox_i18n::format("hen_update.rejected_fmt",
                                    rejected.c_str()),
               ps5ui::Style::Center);
  }
  page.label("id_update_download_section",
             toolbox_i18n::tr("hen_update.section.download"),
             ps5ui::Style::None, kIconDownload);
  if (ready_pending) {
    page.button("id_update_reboot",
                toolbox_i18n::tr("hen_update.reboot"),
                toolbox_i18n::tr("hen_update.reboot.sub"), std::nullopt,
                std::nullopt, ps5ui::Style::None,
                toolbox_i18n::tr("hen_update.reboot.confirm"),
                toolbox_i18n::confirm_phrase())
        .button("id_update_delete",
                toolbox_i18n::tr("hen_update.delete"),
                toolbox_i18n::tr("hen_update.delete.sub"), std::nullopt,
                std::nullopt, ps5ui::Style::None,
                toolbox_i18n::tr("hen_update.delete.confirm"),
                toolbox_i18n::confirm_phrase());
  } else if (newer && manifest.version == rejected) {
    page.button("id_update_download", toolbox_i18n::tr("hen_update.try_again"),
                toolbox_i18n::format("hen_update.try_again.sub",
                                     manifest.version.c_str()));
  } else if (newer) {
    page.button("id_update_download",
                toolbox_i18n::format("hen_update.download_fmt",
                                     manifest.version.c_str()),
                toolbox_i18n::tr("hen_update.download_action.sub"));
  } else {
    page.button("id_update_check", toolbox_i18n::tr("hen_update.check"),
                toolbox_i18n::tr("hen_update.check.sub"));
  }
  if (ready_running)
    page.button("id_update_delete",
                toolbox_i18n::tr("hen_update.delete_running"),
                toolbox_i18n::tr("hen_update.delete_running.sub"),
                std::nullopt, std::nullopt, ps5ui::Style::None,
                toolbox_i18n::tr("hen_update.delete_running.confirm"),
                toolbox_i18n::confirm_phrase());
  page.link("id_update_download_page",
            toolbox_i18n::tr("hen_update.download"),
            "hen_update_releases.xml",
            toolbox_i18n::tr("hen_update.download.sub"))
      .link("id_update_options", toolbox_i18n::tr("hen_update.options"),
            "hen_update_options.xml",
            toolbox_i18n::tr("hen_update.options.sub"));

  model = page.root();
  return true;
}

bool hen_update_options_model(ps5ui::Node &model) {
  ps5ui::Page page("id_hen_update_options",
                   toolbox_i18n::tr("hen_update.options"));
  page.toggle("id_update_auto_check",
              toolbox_i18n::tr("hen_update.auto_check"),
              g_settings.update_auto_check,
              toolbox_i18n::tr("hen_update.auto_check.sub"));
  model = page.root();
  return true;
}

bool hen_update_releases_model(ps5ui::Node &model) {
  ps5ui::Page page("id_hen_update_releases",
                   toolbox_i18n::tr("hen_update.releases.title"));
  const std::string_view channel = selected_channel();
  aniketos::update::Manifest manifest;
  const bool have_manifest = load_cached_manifest(channel, &manifest);
  if (have_manifest) {
    page.label("id_update_release_version",
               toolbox_i18n::format("hen_update.releases.version_fmt",
                                    manifest.version.c_str()),
               ps5ui::Style::Center)
        .label("id_update_release_date",
               toolbox_i18n::format("hen_update.releases.date_fmt",
                                    manifest.published_at.c_str()),
               ps5ui::Style::Center)
        .label("id_update_release_size",
               toolbox_i18n::format("hen_update.releases.size_fmt",
                                    format_size(manifest.size).c_str()),
               ps5ui::Style::Center)
        .label("id_update_release_summary", manifest.summary,
               ps5ui::Style::Center)
        .button("id_update_download",
                toolbox_i18n::tr("hen_update.releases.download"),
                toolbox_i18n::tr("hen_update.download_action.sub"))
        .button("id_update_check", toolbox_i18n::tr("hen_update.check"),
                toolbox_i18n::tr("hen_update.check.sub"));
  } else {
    page.label("id_update_release_none",
               toolbox_i18n::tr("hen_update.releases.no_cache"),
               ps5ui::Style::Center)
        .button("id_update_check", toolbox_i18n::tr("hen_update.check"),
                toolbox_i18n::tr("hen_update.check.sub"));
  }
  model = page.root();
  return true;
}

}

void generate_hen_update_xml(std::string &xml_buffer) {
  ps5ui::Node model;
  hen_update_model(model);
  xml_buffer = aniketos::shellui::settings::publish(model, hen_update_model);
}

void generate_hen_update_options_xml(std::string &xml_buffer) {
  ps5ui::Node model;
  hen_update_options_model(model);
  xml_buffer =
      aniketos::shellui::settings::publish(model, hen_update_options_model);
}

void generate_hen_update_releases_xml(std::string &xml_buffer) {
  ps5ui::Node model;
  hen_update_releases_model(model);
  xml_buffer =
      aniketos::shellui::settings::publish(model, hen_update_releases_model);
}
