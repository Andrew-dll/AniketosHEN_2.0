const AniketosUI::Pui::Runtime &home_runtime() {
  return s_clock_layer ? s_pui_home : s_pui;
}

MonoObject *home_layer() {
  return s_clock_layer ? s_clock_layer : s_host;
}

MonoObject *create_home_label(MonoObject *parent, const char *name,
                              int horizontal, int lines = 1) {
  const AniketosUI::Pui::Runtime &runtime = home_runtime();
  MonoObject *label =
      AniketosUI::Pui::CreateLabel(runtime, parent, name, horizontal, lines);
  if (label && s_clock_layer)
    Set_Property(cls(label), label, "RenderSync", true);
  return label;
}

void create_home_widgets(MonoObject *parent) {
  const AniketosUI::Pui::Runtime &runtime = home_runtime();
  s_widgets.overlay = create_home_label(parent, kOverlayName, 0, 16);
  s_widgets.controls =
      AniketosUI::Pui::CreatePanel(runtime, parent, kControlsName);
  panel_hide(s_widgets.controls);
  s_widgets.control_icon_touchpad = AniketosUI::Pui::CreateSystemImage(
      runtime, s_widgets.controls, "id_anivsh_control_icon_touchpad",
      kTouchPadIcon);
  s_widgets.control_labels[0] =
      create_home_label(s_widgets.controls, "id_anivsh_control_press", 0);
  s_widgets.control_labels[1] =
      create_home_label(s_widgets.controls, "id_anivsh_control_action", 0);
}

void create_widgets() {
  if (!s_host || (s_widgets.overlay && s_widgets.controls &&
                  s_widgets.control_icon_touchpad &&
                  s_widgets.control_labels[0] &&
                  s_widgets.control_labels[1]))
    return;
  for (MonoObject *widget : {s_widgets.overlay, s_widgets.control_labels[0],
                             s_widgets.control_labels[1],
                             s_widgets.control_icon_touchpad, s_widgets.controls,
                             s_widgets.clock_date})
    release_widget(widget);
  s_widgets.overlay = nullptr;
  s_widgets.controls = nullptr;
  s_widgets.control_icon_touchpad = nullptr;
  s_widgets.control_labels[0] = nullptr;
  s_widgets.control_labels[1] = nullptr;
  s_widgets.clock_date = nullptr;
  remove_named(s_host, kOverlayName);
  remove_named(s_host, kControlsName);
  remove_named(s_host, kClockDateName);
  create_home_widgets(home_layer());
  if (s_control_font_handle && mono_gchandle_free)
    mono_gchandle_free(s_control_font_handle);
  s_control_font_handle = 0;
  s_control_font = create_pinned_font(14, 400, s_control_font_handle);
  s_attached = s_widgets.overlay && s_widgets.controls &&
               s_widgets.control_icon_touchpad &&
               s_widgets.control_labels[0] &&
               s_widgets.control_labels[1];
}
