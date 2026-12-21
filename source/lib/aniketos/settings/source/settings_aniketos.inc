constexpr int kVisualMenuRenderPui2 = 0;
constexpr int kVisualMenuRenderPui3 = 1;

int parse_visual_menu_render(const char *value, int default_value) {
  if (equals_ignore_case(value, "pui2")) {
    return kVisualMenuRenderPui2;
  }
  if (equals_ignore_case(value, "pui3")) {
    return kVisualMenuRenderPui3;
  }
  return default_value;
}

float parse_shell_menu_float(const char *value, float default_value) {
  if (!value) {
    return default_value;
  }
  char *end = nullptr;
  const float parsed = std::strtof(value, &end);
  if (end == value || *end != '\0' || parsed != parsed ||
      parsed <= -1.0e6f || parsed >= 1.0e6f) {
    return default_value;
  }
  return parsed;
}

std::string format_shell_menu_float(float value) {
  char buffer[48];
  std::snprintf(buffer, sizeof(buffer), "%.6g", static_cast<double>(value));
  return buffer;
}

void apply_aniketos_keys(IniParser *parser, Settings *out) {
  out->reports_send =
      parse_bool(ini_get(parser, "reports.send"), out->reports_send);
  out->cheats_visual_menu = parse_bool(ini_get(parser, "cheats.visual_menu"),
                                       out->cheats_visual_menu);
  out->cheats_visual_render = parse_visual_menu_render(
      ini_get(parser, "cheats.visual_menu_render"), out->cheats_visual_render);
  out->services_ftpsrv =
      parse_bool(ini_get(parser, "services.ftpsrv"), out->services_ftpsrv);
  out->services_klogsrv =
      parse_bool(ini_get(parser, "services.klogsrv"), out->services_klogsrv);
  out->services_websrv =
      parse_bool(ini_get(parser, "services.websrv"), out->services_websrv);
  out->services_shsrv =
      parse_bool(ini_get(parser, "services.shsrv"), out->services_shsrv);
  out->services_gdbsrv =
      parse_bool(ini_get(parser, "services.gdbsrv"), out->services_gdbsrv);
  out->services_rpcsrv =
      parse_bool(ini_get(parser, "services.rpcsrv"), out->services_rpcsrv);
  out->mounts_external =
      parse_bool(ini_get(parser, "mounts.external"), out->mounts_external);
  if (const char *override_id = ini_get(parser, "account.override_id")) {
    out->account_override_id = override_id;
  }
}

void apply_shell_menu_section(IniParser *parser, Settings *out) {
#define ANIKETOS_SHELL_SETTING_BOOL(name, def)                                   \
  out->name = parse_bool(ini_get(parser, "shell_menu." #name), out->name);
#define ANIKETOS_SHELL_SETTING_INT(name, def)                                    \
  out->name = parse_int_range(ini_get(parser, "shell_menu." #name), out->name,   \
                              -1000000, 1000000);
#define ANIKETOS_SHELL_SETTING_FLOAT(name, def)                                  \
  out->name = parse_shell_menu_float(ini_get(parser, "shell_menu." #name),       \
                                     out->name);
#define ANIKETOS_SHELL_SETTING_STRING(name, def)                                 \
  if (const char *value = ini_get(parser, "shell_menu." #name)) {                \
    out->name = value;                                                           \
  }
#include <aniketos/shell_menu_settings.def>
#undef ANIKETOS_SHELL_SETTING_BOOL
#undef ANIKETOS_SHELL_SETTING_INT
#undef ANIKETOS_SHELL_SETTING_FLOAT
#undef ANIKETOS_SHELL_SETTING_STRING
}

void append_account_section(std::string &text, const Settings &in) {
  text += "[account]\n";
  text += "override_id=" + in.account_override_id + "\n\n";
}

void append_reports_section(std::string &text, const Settings &in) {
  text += "[reports]\n";
  text += "# send shares error reports (failed starts, crashes, failed data imports)\n";
  text += "# with the " ANIKETOS_DIST_NAME " maintainers. Console IDs, serial numbers,\n";
  text += "# IP and MAC addresses, account IDs and user names are removed first.\n";
  text += "# Reports are kept in " ANIKETOS_DIST_DATA_ROOT "/reports either way.\n";
  text += "# Available values: true, false\n";
  text += "send=" + bool_text(in.reports_send) + "\n";
  text += "\n";
}

void append_cheats_visual_keys(std::string &text, const Settings &in) {
  text += "# visual_menu opens the running game's cheats in a menu over the game\n";
  text += "# with L1+L3+R3. Available values: true, false\n";
  text += "visual_menu=" + bool_text(in.cheats_visual_menu) + "\n";
  text += "# visual_menu_render: pui2 draws the classic mod menu, pui3 shows the\n";
  text += "# system's own menu card. Available values: pui2, pui3\n";
  text += "visual_menu_render=";
  text += in.cheats_visual_render == kVisualMenuRenderPui3 ? "pui3" : "pui2";
  text += "\n";
}

void append_services_sections(std::string &text, const Settings &in) {
  text += "\n[services]\n";
  text += "ftpsrv=" + bool_text(in.services_ftpsrv) + "\n";
  text += "klogsrv=" + bool_text(in.services_klogsrv) + "\n";
  text += "websrv=" + bool_text(in.services_websrv) + "\n";
  text += "shsrv=" + bool_text(in.services_shsrv) + "\n";
  text += "gdbsrv=" + bool_text(in.services_gdbsrv) + "\n";
  text += "rpcsrv=" + bool_text(in.services_rpcsrv) + "\n";
  text += "\n[mounts]\n";
  text += "external=" + bool_text(in.mounts_external) + "\n";
}

void append_shell_menu_section(std::string &text, const Settings &in) {
  text += "\n[shell_menu]\n";
  text += "# Shell Menu (TouchPad) and shell appearance. Managed from the menu itself;\n";
  text += "# keys are internal field names and may change between versions.\n";
#define ANIKETOS_SHELL_SETTING_BOOL(name, def)                                   \
  text += std::string(#name "=") + bool_text(in.name) + "\n";
#define ANIKETOS_SHELL_SETTING_INT(name, def)                                    \
  text += std::string(#name "=") + std::to_string(in.name) + "\n";
#define ANIKETOS_SHELL_SETTING_FLOAT(name, def)                                  \
  text += std::string(#name "=") + format_shell_menu_float(in.name) + "\n";
#define ANIKETOS_SHELL_SETTING_STRING(name, def)                                 \
  text += std::string(#name "=") + in.name + "\n";
#include <aniketos/shell_menu_settings.def>
#undef ANIKETOS_SHELL_SETTING_BOOL
#undef ANIKETOS_SHELL_SETTING_INT
#undef ANIKETOS_SHELL_SETTING_FLOAT
#undef ANIKETOS_SHELL_SETTING_STRING
}
