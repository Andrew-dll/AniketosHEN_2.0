void style_clock_date_label(MonoObject *label) {
  MonoClass *klass = cls(label);
  Set_Property(klass, label, "VerticalAlignment", 0);
  Set_Property(klass, label, "MaxLineCount", 1);
  Set_Property(klass, label, "TextTrimming", 0);
  Set_Property(klass, label, "FitWidthToText", false);
  Set_Property(klass, label, "FitHeightToText", false);
  Set_Property(klass, label, "EnableThemedColor", false);
  Set_Property(klass, label, "EnableThemedShadowColor", false);
  Set_Property(klass, label, "HorizontalAlignment", 1);
}

void update_clock_date() {
  static ShellClock::DateOverlayState state;
  ShellClock::GetDateOverlayState(&state);
  float clock_opacity = s_clock_layer ? 1.0f : 0.0f;
  if (!s_clock_layer)
    ShellClock::GetNativeClockOpacity(&clock_opacity);
  const bool visible = state.wanted && clock_opacity > 0.0f;

  struct AppliedDate {
    MonoObject *widget = nullptr;
    MonoObject *font = nullptr;
    float x = 0.0f;
    float y = 0.0f;
    float width = 0.0f;
    float height = 0.0f;
    float opacity = -1.0f;
  };
  static AppliedDate applied;
  if (applied.widget != s_widgets.clock_date) {
    applied = {};
    applied.widget = s_widgets.clock_date;
  }

  if (!visible) {
    if (s_widgets.clock_date && std::fabs(applied.opacity) > 0.001f) {
      Set_Property(cls(s_widgets.clock_date), s_widgets.clock_date, "Opacity",
                   0.0f);
      applied.opacity = 0.0f;
      label_text(s_widgets.clock_date, "");
    }
    return;
  }

  if (!s_widgets.clock_date) {
    if (!s_clock_layer)
      remove_named(s_host, kClockDateName);
    s_widgets.clock_date = create_home_label(home_layer(), kClockDateName, 1);
    if (!s_widgets.clock_date)
      return;
    style_clock_date_label(s_widgets.clock_date);
    applied = {};
    applied.widget = s_widgets.clock_date;
  }

  MonoObject *label = s_widgets.clock_date;
  MonoClass *klass = cls(label);
  const float scale_x = s_viewport_width / kReferenceWidth;
  const float scale_y = s_viewport_height / kReferenceHeight;
  const int font_size =
      std::max(1, static_cast<int>(std::lround(state.font_size * scale_y)));
  if (!s_clock_date_font || s_clock_date_font_size != font_size) {
    if (s_clock_date_font_handle && mono_gchandle_free)
      mono_gchandle_free(s_clock_date_font_handle);
    s_clock_date_font_handle = 0;
    s_clock_date_font =
        create_pinned_font(font_size, 400, s_clock_date_font_handle);
    s_clock_date_font_size = s_clock_date_font ? font_size : 0;
  }
  if (s_clock_date_font && applied.font != s_clock_date_font) {
    Set_Property_Invoke(klass, label, "Font", s_clock_date_font);
    applied.font = s_clock_date_font;
  }

  constexpr float kMinDateWidth = 180.0f;
  constexpr float kMaxDateWidth = 720.0f;
  constexpr float kDateHorizontalPadding = 44.0f;
  constexpr float kMinTimeWidth = 52.0f;
  constexpr float kDefaultTimeInset = 84.0f;
  constexpr float kMinDateHeight = 30.0f;
  constexpr float kDateLineHeight = 1.75f;
  constexpr float kDefaultTimeBottom = 80.0f;
  constexpr float kBaseDateGap = 6.0f;

  const float width = std::clamp(
      approximate_text_width(state.text.c_str(),
                             static_cast<float>(font_size)) +
          kDateHorizontalPadding * scale_x,
      kMinDateWidth * scale_x, kMaxDateWidth * scale_x);
  const float time_width =
      std::max(state.time_width, kMinTimeWidth * scale_x);
  const bool time_center_known =
      state.has_global_time_geometry && state.time_center_x > 0.0f &&
      state.time_center_x < home_layout_width();
  const float time_right =
      time_center_known
          ? state.time_center_x + time_width * 0.5f
          : home_layout_width() - kDefaultTimeInset * scale_x;
  const float x = std::clamp(
      time_right - time_width * 0.5f - width * 0.5f, 0.0f,
      std::max(0.0f, home_layout_width() - width));
  const float height =
      std::max(kMinDateHeight * scale_y,
               static_cast<float>(font_size) * kDateLineHeight);
  const bool time_bottom_valid =
      state.has_global_time_geometry && state.time_text_bottom_y > 0.0f &&
      state.time_text_bottom_y < s_viewport_height;
  const float time_bottom =
      time_bottom_valid ? state.time_text_bottom_y
                        : kDefaultTimeBottom * scale_y;
  const float date_gap =
      std::max(0.0f, kBaseDateGap + static_cast<float>(state.date_spacing));
  const float requested_y = time_bottom + date_gap * scale_y;
  const float y = std::clamp(
      requested_y, 0.0f, std::max(0.0f, s_viewport_height - height));

  label_text(label, state.text);
  set_color(klass, label, "TextColor",
            {state.r / 255.0f, state.g / 255.0f, state.b / 255.0f, 1.0f});
  if (std::fabs(applied.opacity - clock_opacity) > 0.001f) {
    Set_Property(klass, label, "Opacity", clock_opacity);
    applied.opacity = clock_opacity;
  }
  if (std::fabs(applied.x - x) > 0.01f || std::fabs(applied.y - y) > 0.01f ||
      std::fabs(applied.width - width) > 0.01f ||
      std::fabs(applied.height - height) > 0.01f) {
    label_geometry(label, x, y, width, height);
    applied.x = x;
    applied.y = y;
    applied.width = width;
    applied.height = height;
  }
}
