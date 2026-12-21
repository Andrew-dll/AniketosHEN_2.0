#include "aniketos_shell/core/embedded_assets.hpp"

#include "aniketos_shell/core/rco_names.hpp"
#include "aniketos_theme/logo_tint.hpp"
#include "aniketos_ui/monotonic_clock.hpp"
#include "png_encode.hpp"
#include "shellui_types.hpp"
#include "x5guard/diag.hpp"

#include <aniketos/distribution.h>
#include <aniketos/fs.h>
#include <aniketos/notify.h>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <dirent.h>
#include <fcntl.h>
#include <mutex>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

extern "C" {
extern const unsigned char aniketos_icon_png_start[];
extern const unsigned char aniketos_icon_png_end[];
extern const unsigned char aniketos_icon_rgba_start[];
extern const unsigned char aniketos_icon_rgba_end[];
extern const unsigned char home_menu_internet_on_png_start[];
extern const unsigned char home_menu_internet_on_png_end[];
extern const unsigned char home_menu_internet_off_png_start[];
extern const unsigned char home_menu_internet_off_png_end[];
extern const unsigned char home_background_vignette_png_start[];
extern const unsigned char home_background_vignette_png_end[];
extern const unsigned char home_background_edges_png_start[];
extern const unsigned char home_background_edges_png_end[];
}

namespace {

namespace Diag = X5Guard::Diag;
constexpr const char *kComponent = "EmbeddedAssets";

constexpr int kLogoSide = 512;
constexpr uint64_t kLogoRestMs = 1000;

std::atomic<int> s_logo_colour{-1};
std::atomic<uint64_t> s_logo_held_until_ms{0};
std::mutex s_logo_mutex;
char s_logo_path[160];

struct EmbeddedImage {
  const char *file;
  const unsigned char *start;
  const unsigned char *end;
  char path[160]{};
  bool tried = false;
};

bool write_file(const char *path, const void *data, size_t size) {
  const int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
  if (fd < 0)
    return false;
  const bool written = write(fd, data, size) == static_cast<ssize_t>(size);
  close(fd);
  if (!written)
    unlink(path);
  return written;
}

const char *written_path(EmbeddedImage &image) {
  if (image.tried)
    return image.path;
  image.tried = true;
  const size_t size = static_cast<size_t>(image.end - image.start);
  char candidate[160];
  std::snprintf(candidate, sizeof(candidate), "%s/%s",
                ANIKETOS_DIST_USER_DATA_ROOT, image.file);
  struct stat st {};
  if ((stat(candidate, &st) != 0 || static_cast<size_t>(st.st_size) != size) &&
      !write_file(candidate, image.start, size)) {
    Diag::Note(Diag::Kind::File, image.file, false,
               "write to " + std::string(candidate) + " failed, errno " +
                   std::to_string(errno),
               kComponent);
    return image.path;
  }
  Diag::Note(Diag::Kind::File, image.file, true, std::string(), kComponent);
  std::snprintf(image.path, sizeof(image.path), "%s", candidate);
  return image.path;
}

bool clear_logo_folder() {
  DIR *folder = opendir(ANIKETOS_LOGO_DIR);
  if (!folder)
    return false;
  bool any = false;
  while (const dirent *entry = readdir(folder)) {
    if (entry->d_name[0] != '.') {
      unlink((std::string(ANIKETOS_LOGO_DIR) + "/" + entry->d_name).c_str());
      any = true;
    }
  }
  closedir(folder);
  return any;
}

void write_notification_logo(const void *data, size_t size) {
  (void)write_file_atomic_if_changed(ANIKETOS_NOTIFY_ICON_PATH, data, size);
}

const char *coloured_logo() {
  const int red = std::clamp(g_settings.logo_color_r, 0, 255);
  const int green = std::clamp(g_settings.logo_color_g, 0, 255);
  const int blue = std::clamp(g_settings.logo_color_b, 0, 255);
  const int colour = (red << 16) | (green << 8) | blue;
  std::lock_guard<std::mutex> lock(s_logo_mutex);
  if (colour == s_logo_colour.load(std::memory_order_relaxed) ||
      (s_logo_path[0] &&
       AniketosUI::MonotonicMs() <
           s_logo_held_until_ms.load(std::memory_order_relaxed)))
    return s_logo_path;
  s_logo_colour.store(colour, std::memory_order_relaxed);
  s_logo_path[0] = '\0';
  std::vector<uint8_t> pixels(aniketos_icon_rgba_start, aniketos_icon_rgba_end);
  if (pixels.size() != kLogoSide * kLogoSide * 4)
    return s_logo_path;
  LogoTint::Apply(pixels.data(), pixels.size() / 4, red, green, blue);
  const std::vector<uint8_t> png = Png::Encode(kLogoSide, kLogoSide, pixels);
  (void)mkdir(ANIKETOS_LOGO_DIR, 0777);
  clear_logo_folder();
  char candidate[160];
  std::snprintf(candidate, sizeof(candidate), "%s/%06x.png", ANIKETOS_LOGO_DIR,
                colour);
  if (write_file(candidate, png.data(), png.size())) {
    std::snprintf(s_logo_path, sizeof(s_logo_path), "%s", candidate);
    write_notification_logo(png.data(), png.size());
  } else {
    Diag::Note(Diag::Kind::File, ANIKETOS_LOGO_DIR, false,
               "coloured logo not written, errno " + std::to_string(errno),
               kComponent);
  }
  return s_logo_path;
}

}

void HoldAniketosIcon() {
  s_logo_held_until_ms.store(AniketosUI::MonotonicMs() + kLogoRestMs,
                             std::memory_order_relaxed);
}

const char *stock_icon_path() {
  static EmbeddedImage stock = {"aniketos_icon.png", aniketos_icon_png_start,
                                aniketos_icon_png_end};
  return written_path(stock);
}

const char *AniketosIconPath() {
  static std::atomic<bool> stock_checked{false};
  if (g_settings.logo_color_enabled) {
    stock_checked.store(false, std::memory_order_relaxed);
    const char *coloured = coloured_logo();
    if (*coloured)
      return coloured;
  } else if (!stock_checked.exchange(true, std::memory_order_relaxed)) {
    std::lock_guard<std::mutex> lock(s_logo_mutex);
    const bool had_coloured_logo = clear_logo_folder();
    s_logo_colour.store(-1, std::memory_order_relaxed);
    s_logo_path[0] = '\0';
    if (had_coloured_logo)
      write_notification_logo(
          aniketos_icon_png_start,
          static_cast<size_t>(aniketos_icon_png_end - aniketos_icon_png_start));
  }
  return stock_icon_path();
}

const char *UpdateManagerIconPath() { return stock_icon_path(); }

const char *HenButtonGlyph() {
  static constexpr const char *kIconSet =
      "/system_ex/vsh_asset/Sce.PlayStation.PUI_UI3.rco";
  static constexpr const char *kGlyph = "troubleshoot";
  if (g_settings.hen_button_icon != 1)
    return "";
  static const bool present = [] {
    const int fd = open(kIconSet, O_RDONLY);
    unsigned char head[RcoNames::kHeaderSize];
    std::string evidence = fd < 0
                               ? "open failed, errno " + std::to_string(errno)
                               : "header unreadable";
    bool found = false;
    if (fd >= 0 &&
        read(fd, head, sizeof(head)) == static_cast<ssize_t>(sizeof(head))) {
      const size_t end = RcoNames::TableEnd(head, sizeof(head));
      evidence = "name table end " + std::to_string(end);
      if (end && end <= (8u << 20)) {
        std::vector<unsigned char> names(end);
        found = pread(fd, names.data(), end, 0) == static_cast<ssize_t>(end) &&
                RcoNames::Has(names.data(), end,
                              (std::string("iconid_") + kGlyph).c_str());
        evidence += found ? "" : ", iconid_troubleshoot not in it";
      } else {
        evidence += ", out of range";
      }
    }
    Diag::Note(Diag::Kind::File,
               "Sce.PlayStation.PUI_UI3.rco:iconid_troubleshoot", found,
               evidence, "HenButton");
    if (fd >= 0)
      close(fd);
    return found;
  }();
  return present ? kGlyph : "";
}

const char *HomeEffectImagePath(HomeEffectImage image) {
  static EmbeddedImage images[] = {
      {"home_vignette.png", home_background_vignette_png_start,
       home_background_vignette_png_end},
      {"home_edges.png", home_background_edges_png_start,
       home_background_edges_png_end}};
  return written_path(images[static_cast<int>(image)]);
}

const char *InternetIconPath(bool enabled) {
  static EmbeddedImage on = {"internet_on.png", home_menu_internet_on_png_start,
                             home_menu_internet_on_png_end};
  static EmbeddedImage off = {"internet_off.png",
                              home_menu_internet_off_png_start,
                              home_menu_internet_off_png_end};
  return written_path(enabled ? on : off);
}
