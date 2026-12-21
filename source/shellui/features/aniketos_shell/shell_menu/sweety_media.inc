namespace SweetyMedia {

namespace K = AniketosUI::Kit;

constexpr long long kMaxPictureBytes = 32ll * 1024 * 1024;

uint32_t ReadBe32(const uint8_t *p) {
  return static_cast<uint32_t>(p[0]) << 24 |
         static_cast<uint32_t>(p[1]) << 16 |
         static_cast<uint32_t>(p[2]) << 8 | p[3];
}

uint64_t ReadBe64(const uint8_t *p) {
  return static_cast<uint64_t>(ReadBe32(p)) << 32 | ReadBe32(p + 4);
}

double Mp4Seconds(const std::string &path) {
  FILE *file = std::fopen(path.c_str(), "rb");
  if (!file)
    return -1;
  double seconds = -1;
  uint8_t head[16];
  uint64_t at = 0;
  for (int boxes = 0; boxes < 64 && seconds < 0; ++boxes) {
    if (std::fseek(file, static_cast<long>(at), SEEK_SET) != 0 ||
        std::fread(head, 1, 8, file) != 8)
      break;
    uint64_t size = ReadBe32(head);
    uint64_t header = 8;
    if (size == 1) {
      if (std::fread(head + 8, 1, 8, file) != 8)
        break;
      size = ReadBe64(head + 8);
      header = 16;
    }
    if (std::memcmp(head + 4, "moov", 4) == 0) {
      uint8_t moov[4096];
      const size_t n = std::fread(moov, 1, sizeof moov, file);
      for (size_t c = 0; c + 8 <= n;) {
        const uint32_t child = ReadBe32(moov + c);
        if (std::memcmp(moov + c + 4, "mvhd", 4) == 0) {
          if (c + 12 > n)
            break;
          const bool v1 = moov[c + 8] == 1;
          if (c + 8 + (v1 ? 32 : 20) > n)
            break;
          const uint8_t *m = moov + c + 8;
          const uint32_t scale = ReadBe32(m + (v1 ? 20 : 12));
          const uint64_t length = v1 ? ReadBe64(m + 24) : ReadBe32(m + 16);
          if (scale && length != (v1 ? ~0ull : 0xFFFFFFFFull))
            seconds = static_cast<double>(length) / scale;
          break;
        }
        if (child < 8)
          break;
        c += child;
      }
      break;
    }
    if (size < header)
      break;
    at += size;
  }
  std::fclose(file);
  return seconds;
}

std::string FormatLength(double seconds) {
  if (seconds < 0)
    return "";
  const long s = std::lround(seconds);
  char text[32];
  if (s >= 3600)
    std::snprintf(text, sizeof text, "%ld:%02ld:%02ld", s / 3600, s / 60 % 60,
                  s % 60);
  else
    std::snprintf(text, sizeof text, "%ld:%02ld", s / 60, s % 60);
  return text;
}

std::string FormatSize(long long bytes) {
  if (bytes < 1024)
    return std::to_string(bytes) + " B";
  char text[48];
  if (bytes < 1024 * 1024)
    std::snprintf(text, sizeof text, "%.0f KB", static_cast<double>(bytes) / 1024.0);
  else if (bytes < 1024ll * 1024 * 1024)
    std::snprintf(text, sizeof text, "%.1f MB",
                  static_cast<double>(bytes) / (1024.0 * 1024.0));
  else
    std::snprintf(text, sizeof text, "%.2f GB",
                  static_cast<double>(bytes) / (1024.0 * 1024.0 * 1024.0));
  return text;
}

std::string CachedVideoLength(const std::string &path, const struct stat &info) {
  static std::string last_path, last_text;
  static time_t last_mtime = 0;
  static off_t last_size = -1;
  if (path != last_path || info.st_mtime != last_mtime ||
      info.st_size != last_size) {
    last_path = path;
    last_mtime = info.st_mtime;
    last_size = info.st_size;
    last_text = FormatLength(Mp4Seconds(path));
  }
  return last_text;
}

K::Rgb RgbFromInt(int r, int g, int b) {
  return {std::clamp(r, 0, 255) / 255.0f, std::clamp(g, 0, 255) / 255.0f,
          std::clamp(b, 0, 255) / 255.0f};
}

bool IsPictureFile(const std::string &path) {
  struct stat info {};
  if (stat(path.c_str(), &info) != 0 || !S_ISREG(info.st_mode) ||
      info.st_size <= 0)
    return false;
  return info.st_size <= kMaxPictureBytes;
}

Sweety::Media FilePreview(const Option &option) {
  Sweety::Media media;
  const std::vector<std::string> *files = nullptr;
  int index = 0;
  const char *icon = "iconid_photo";
  bool video = false;
  switch (option.id) {
  case OptionId::HomeImageFile:
    files = &HomeVideo::Images();
    index = home_image_index();
    break;
  case OptionId::AccountAvatarFile:
    files = &AccountAvatar::Files();
    index = account_avatar_index();
    icon = "iconid_person";
    break;
  case OptionId::HomeVideoFile:
    files = &HomeVideo::Videos();
    index = home_video_index();
    icon = "iconid_control_play";
    video = true;
    break;
  default:
    return media;
  }
  if (files->empty())
    return media;
  const std::string &path = (*files)[static_cast<size_t>(
      std::clamp(index, 0, static_cast<int>(files->size()) - 1))];
  struct stat info {};
  if (stat(path.c_str(), &info) != 0 || !S_ISREG(info.st_mode))
    return media;
  media.kind = Sweety::PreviewKind::File;
  media.name = AniketosUI::FileName(path);
  media.icon = K::Icon(icon);
  if (video) {
    const std::string length = CachedVideoLength(path, info);
    const std::string size = info.st_size > 0 ? FormatSize(info.st_size) : "";
    if (!length.empty() && !size.empty())
      media.detail = length + " \xC2\xB7 " + size;
    else
      media.detail = length.empty() ? size : length;
  } else if (info.st_size > 0 && info.st_size <= kMaxPictureBytes) {
    media.picture = path;
  }
  return media;
}

int CurrentTileShape() {
  if (!AniketosTheme::CustomizationOn() || !g_settings.shell_tiles_circular)
    return 0;
  return g_settings.shell_tiles_corner_radius >= 100 ? 2 : 1;
}

Sweety::Media TilePreview(const std::string &icon, const std::string &name,
                          std::string detail) {
  Sweety::Media media;
  media.kind = Sweety::PreviewKind::Tile;
  media.pinned = true;
  media.tile_shape = CurrentTileShape();
  media.tile_rounding = std::clamp(g_settings.shell_tiles_corner_radius, 0, 100);
  media.tile_icon = icon;
  media.name = HomeTabsStore::MenuName(name);
  media.detail = std::move(detail);
  return media;
}

Sweety::Media ClockPreview() {
  Sweety::Media media;
  media.kind = Sweety::PreviewKind::Clock;
  media.pinned = true;
  media.clock_on = AniketosTheme::CustomizationOn() && g_settings.shell_clock_enabled;
  media.icon = K::Icon("iconid_date_time");
  if (!media.clock_on) {
    media.detail = tr("vsh.clock.preview_off");
    return media;
  }
  media.clock_date = g_settings.shell_clock_show_date;
  media.clock_time = ShellClock::PreviewTime();
  if (media.clock_date)
    media.clock_date_text = ShellClock::PreviewDate();
  media.clock_time_color = RgbFromInt(g_settings.shell_clock_time_r,
                                      g_settings.shell_clock_time_g,
                                      g_settings.shell_clock_time_b);
  media.clock_date_color = RgbFromInt(g_settings.shell_clock_date_r,
                                      g_settings.shell_clock_date_g,
                                      g_settings.shell_clock_date_b);
  media.clock_time_size = std::clamp(g_settings.shell_clock_time_font_size, 24, 56);
  media.clock_date_size = std::clamp(g_settings.shell_clock_date_font_size, 10, 28);
  media.clock_date_gap = std::clamp(g_settings.shell_clock_date_spacing, -80, 160);
  return media;
}

Sweety::Media GamePreview() {
  const std::vector<GameIcons::GameEntry> games = GameIcons::Games(false);
  if (games.empty())
    return TilePreview("", "", tr("vsh.game_icons.no_games"));
  const GameIcons::GameEntry &game =
      games[std::min(s_game_icon_game, games.size() - 1)];
  return TilePreview(game.icon, game.name, game.id);
}

const char *PresenceKey(int dot) {
  switch (dot) {
  case 1: return "vsh.home_presence.online";
  case 2: return "vsh.home_presence.busy";
  case 3: return "vsh.home_presence.offline";
  default: return "vsh.home_presence.system";
  }
}

Sweety::Media ProfilePreview() {
  Sweety::Media media;
  media.kind = Sweety::PreviewKind::Profile;
  media.pinned = true;
  media.presence = std::clamp(
      AniketosTheme::CustomizationOn() ? g_settings.home_presence_dot : 0, 0, 3);
  media.name = tr(PresenceKey(media.presence));
  if (!g_settings.account_avatar_enabled)
    return media;
  const std::vector<std::string> &files = AccountAvatar::Files();
  if (files.empty())
    return media;
  const std::string &path =
      files[static_cast<size_t>(std::clamp(account_avatar_index(), 0,
                                           static_cast<int>(files.size()) - 1))];
  if (IsPictureFile(path))
    media.avatar = path;
  return media;
}

std::string ImportUrl(const std::string &folder) {
  char ip[ANIKETOS_NET_IP_ADDRESS_SIZE]{};
  if (aniketos_net_get_ip_address(ip, sizeof ip) != ANIKETOS_NET_IP_OK || !ip[0] ||
      std::strcmp(ip, "0.0.0.0") == 0)
    return {};
  const int port = std::clamp(g_settings.connect_server_port, 1024, 65535);
  std::string url = connect_url(ip, port) + "#/files";
  size_t at = 0;
  while (at < folder.size()) {
    const size_t start = folder.find_first_not_of('/', at);
    if (start == std::string::npos)
      break;
    const size_t end = folder.find('/', start);
    url += "/" + folder.substr(start, end == std::string::npos ? end : end - start);
    if (end == std::string::npos)
      break;
    at = end;
  }
  return url;
}

std::string WriteImportQr(const std::string &url) {
  uint64_t hash = 1469598103934665603ull;
  for (unsigned char c : url) {
    hash ^= c;
    hash *= 1099511628211ull;
  }
  char name[48];
  std::snprintf(name, sizeof name, "import_%016llx.png",
                static_cast<unsigned long long>(hash));
  constexpr const char *kDir = ANIKETOS_DIST_USER_DATA_ROOT "/connect";
  const std::string path = std::string(kDir) + "/" + name;
  struct stat cached {};
  if (stat(path.c_str(), &cached) == 0 && S_ISREG(cached.st_mode) &&
      cached.st_size > 0)
    return path;
  QrLook look;
  look.from = 0x000000;
  look.to = 0x000000;
  look.max_side = 620;
  look.quiet = 4;
  look.corner = 18;
  int made = 0;
  const std::vector<uint8_t> png = connect_qr_png(url, look, &made);
  if (png.empty() || made <= 0)
    return {};
  struct stat st {};
  if (stat(path.c_str(), &st) == 0 && S_ISREG(st.st_mode) &&
      st.st_size == static_cast<off_t>(png.size()))
    return path;
  (void)mkdir(ANIKETOS_DIST_USER_DATA_ROOT, 0777);
  (void)mkdir(kDir, 0777);
  const std::string tmp = path + ".tmp";
  FILE *out = std::fopen(tmp.c_str(), "wb");
  if (!out)
    return {};
  const bool written = std::fwrite(png.data(), 1, png.size(), out) == png.size();
  const bool closed = std::fclose(out) == 0;
  if (!written || !closed || std::rename(tmp.c_str(), path.c_str()) != 0) {
    (void)unlink(tmp.c_str());
    return {};
  }
  return path;
}

Sweety::Media ImportPreview(const std::string &folder) {
  Sweety::Media media;
  media.kind = Sweety::PreviewKind::Qr;
  media.icon = K::Icon("iconid_network");
  if (!g_settings.connect_server_enabled) {
    media.qr_on = false;
    media.name = tr("vsh.import.action");
    media.detail = tr("vsh.import.server_off");
    return media;
  }
  const std::string url = ImportUrl(folder);
  if (url.empty()) {
    media.qr_on = false;
    media.name = tr("vsh.import.action");
    media.detail = tr("connect.status.no_network");
    return media;
  }
  media.picture = WriteImportQr(url);
  if (media.picture.empty()) {
    media.qr_on = false;
    media.name = tr("vsh.import.action");
    media.detail = tr("vsh.import.qr_failed");
    return media;
  }
  media.detail = tr("connect.card.scan");
  return media;
}

Sweety::Media PreviewFor(Page page, const std::vector<Option> &options,
                         int focus) {
  switch (page) {
  case Page::ShellClockTime:
  case Page::ShellClockDate:
    return ClockPreview();
  case Page::HomeTileShape: {
    const int shape = CurrentTileShape();
    const char *name = tr(shape == 0   ? "vsh.tiles.shape_standard"
                          : shape == 1 ? "vsh.tiles.shape_rounded"
                                       : "vsh.tiles.shape_circle");
    return TilePreview("", name, tr("vsh.tiles.shape"));
  }
  case Page::HomeGameIcons:
    return {};
  case Page::HomeGameIconChange: {
    if (focus < 0 || focus >= static_cast<int>(options.size()))
      return {};
    const Option &option = options[static_cast<size_t>(focus)];
    if (option.id == OptionId::ImportFiles)
      return ImportPreview(option.external_key);
    if (!g_settings.game_icons_enabled ||
        (option.id != OptionId::GameIconGame &&
         option.id != OptionId::GameIconFile))
      return {};
    return GamePreview();
  }
  case Page::HomeProfile:
  case Page::HomeAvatar: {
    if (focus >= 0 && focus < static_cast<int>(options.size()) &&
        options[static_cast<size_t>(focus)].id == OptionId::ImportFiles)
      return ImportPreview(options[static_cast<size_t>(focus)].external_key);
    return ProfilePreview();
  }
  case Page::SystemBranding: {
    Sweety::Media media;
    media.kind = Sweety::PreviewKind::System;
    media.pinned = true;
    media.name = tr("vsh.hen_icon.title");
    media.picture = g_settings.hen_button_icon == 1
                        ? K::Icon("iconid_troubleshoot")
                        : AniketosIconPath();
    media.detail = g_settings.hen_button_icon == 1 ? tr("vsh.hen_icon.toolbox")
                                                   : tr("vsh.hen_icon.logo");
    return media;
  }
  default:
    break;
  }
  if (focus < 0 || focus >= static_cast<int>(options.size()))
    return {};
  const Option &option = options[static_cast<size_t>(focus)];
  if (option.id == OptionId::ImportFiles)
    return ImportPreview(option.external_key);
  return FilePreview(option);
}

}
