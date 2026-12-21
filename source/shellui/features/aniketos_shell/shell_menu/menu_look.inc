bool same_menu_style(const AniketosUI::MenuStyle &a,
                     const AniketosUI::MenuStyle &b) {
  return a.color_animation == b.color_animation &&
         a.color_animation_speed == b.color_animation_speed &&
         std::fabs(a.accent.r - b.accent.r) < 0.0001f &&
         std::fabs(a.accent.g - b.accent.g) < 0.0001f &&
         std::fabs(a.accent.b - b.accent.b) < 0.0001f;
}

AniketosUI::MenuStyle active_menu_style() {
  const AniketosUI::MenuStyle configured =
      AniketosUI::StyleFromShellSettings(g_settings);
  if (!s_menu_visual_style_initialized ||
      !same_menu_style(s_menu_visual_style, configured)) {
    s_menu_visual_style = configured;
    s_menu_visual_style_initialized = true;
    s_menu_visual_phase_origin_ms = MonotonicMs();
    s_menu_color_frame_valid = false;
  }
  return s_menu_visual_style;
}

bool light_menu_appearance() {
  return g_settings.vsh_menu_appearance == 1;
}

bool show_menu_controls() {
  return g_settings.vsh_show_controls;
}

const char *open_control_text() {
  return tr("vsh.ctrl.to_open");
}

const char *close_control_text() {
  return tr("vsh.ctrl.to_close");
}

uint64_t active_menu_color_frame_ms() {
  (void)active_menu_style();
  const uint64_t now = MonotonicMs();
  return now >= s_menu_visual_phase_origin_ms
             ? now - s_menu_visual_phase_origin_ms
             : 0;
}

uint64_t sampled_color_frame_ms() {
  return s_menu_color_frame_valid ? s_menu_color_frame_ms
                                  : active_menu_color_frame_ms();
}

Color accent_color(float alpha = 1.0f) {
  if (AniketosTheme::GlobalTheme::Active()) {
    const uint64_t sample_ms =
        s_menu_color_frame_valid ? s_global_color_sample_ms : MonotonicMs();
    const AniketosTheme::RGB global =
        AniketosTheme::GlobalTheme::Color(sample_ms);
    return {global.r, global.g, global.b, alpha};
  }
  return AniketosUI::AnimatedColor(active_menu_style(),
                                   sampled_color_frame_ms(), alpha);
}
