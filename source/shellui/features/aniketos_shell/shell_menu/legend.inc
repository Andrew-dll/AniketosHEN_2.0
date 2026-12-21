int s_controls_settle_frames = 0;

float read_label_metric(MonoObject *label, const char *method) {
  float value = NAN;
  AniketosUI::Reflect::FloatProperty(label, method, &value);
  return value;
}

void update_controls() {
  if (!s_widgets.controls)
    return;

  const bool show_controls = show_menu_controls();
  constexpr float kHeight = 28.0f;
  constexpr float kOuterMargin = 4.0f;
  constexpr float kHorizontalPadding = 6.0f;
  constexpr float kGlyphTextGap = 5.0f;
  constexpr float kIconHeight = 16.0f;
  constexpr float kIconY = (kHeight - kIconHeight) / 2.0f;
  constexpr float kTouchPadIconWidth = 24.0f;
  constexpr float kControlTextSize = 14.0f;
  constexpr float kBaselineY = kHeight / 2.0f + kControlTextSize * 0.35f;
  constexpr int kSettleFrames = 90;
  constexpr int kStableReads = 3;

  struct LabelMetrics {
    MonoObject *label = nullptr;
    MonoObject *font = nullptr;
    uint64_t host_generation = 0;
    int font_generation = 0;
    std::string text;
    float box = 0.0f;
    float width = 0.0f;
    float baseline = kControlTextSize;
    float read_width = 0.0f;
    float read_baseline = 0.0f;
    int stable_reads = 0;
    float x = -1.0f;
    float y = -1.0f;
  };
  static LabelMetrics metrics[kControlLabelCount];
  const int font_generation = AniketosTheme::CustomFont::Generation();
  const bool settling = s_controls_settle_frames > 0;
  float x = kHorizontalPadding;
  int next_label = 0;

  const auto place_text_label = [&](const char *text) {
    if (next_label >= kControlLabelCount)
      return;
    const int label_index = next_label++;
    MonoObject *label = s_widgets.control_labels[label_index];
    LabelMetrics &entry = metrics[label_index];
    const bool changed =
        entry.label != label || entry.font != s_control_font ||
        entry.host_generation != s_host_generation ||
        entry.font_generation != font_generation || entry.text != text;
    if (changed) {
      label_text(label, text);
      if (s_control_font)
        Set_Property_Invoke(cls(label), label, "Font", s_control_font);
      Set_Property(cls(label), label, "MaxLineCount", 1);
      Set_Property(cls(label), label, "TextTrimming", 0);
      Set_Property(cls(label), label, "HorizontalAlignment", 0);
      Set_Property(cls(label), label, "VerticalAlignment", 0);
      entry = {};
      entry.label = label;
      entry.font = s_control_font;
      entry.host_generation = s_host_generation;
      entry.font_generation = font_generation;
      entry.text = text;
      entry.width = std::max(
          2.0f, std::ceil(approximate_text_width(text, kControlTextSize)));
      entry.box = entry.width * 2.0f + 32.0f;
      s_controls_settle_frames = kSettleFrames;
    } else if (settling) {
      const float width = read_label_metric(label, "GetTextWidth");
      const float baseline =
          read_label_metric(label, "GetBottomBaselineY") -
          Get_Property<float>(cls(label), label, "Y");
      const bool valid = std::isfinite(width) && width > 0.5f &&
                         width < entry.box - 0.5f && std::isfinite(baseline) &&
                         baseline > 0.0f && baseline < kHeight;
      if (valid && std::fabs(width - entry.read_width) < 0.25f &&
          std::fabs(baseline - entry.read_baseline) < 0.25f) {
        if (++entry.stable_reads == kStableReads) {
          entry.width = std::ceil(width);
          entry.baseline = baseline;
        }
      } else {
        entry.stable_reads = 0;
      }
      entry.read_width = width;
      entry.read_baseline = baseline;
    }
    const float y = std::round(kBaselineY - entry.baseline);
    if (entry.x != x || entry.y != y) {
      label_geometry(label, x, y, entry.box, kHeight);
      entry.x = x;
      entry.y = y;
    }
    x += entry.width;
  };

  if (show_controls) {
    place_text_label(tr("vsh.ctrl.press"));
    x += kGlyphTextGap;
    image_geometry(s_widgets.control_icon_touchpad, x, kIconY,
                   kTouchPadIconWidth, kIconHeight);
    x += kTouchPadIconWidth + kGlyphTextGap;
    place_text_label(IsVisible() ? close_control_text() : open_control_text());
  } else {
    image_geometry(s_widgets.control_icon_touchpad, 0.0f, 0.0f, 0.0f, 0.0f,
                   false);
  }

  const float control_width =
      show_controls ? std::ceil(x + kHorizontalPadding) : 0.0f;
  panel_geometry(s_widgets.controls, kOuterMargin,
                 s_viewport_height - kOuterMargin - kHeight, control_width,
                 show_controls ? kHeight : 0.0f);
  panel_hide(s_widgets.controls);
  for (int i = next_label; i < kControlLabelCount; ++i) {
    clear_label(s_widgets.control_labels[i]);
    metrics[i] = {};
  }
}
