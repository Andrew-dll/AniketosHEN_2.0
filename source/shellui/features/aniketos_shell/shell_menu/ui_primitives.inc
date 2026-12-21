const char *tr(const char *key);

MonoObject *create_pinned_font(int size, int weight, uint32_t &handle) {
  handle = 0;
  MonoObject *font = CreateUIFont(size, 0, weight);
  if (!font || !mono_gchandle_new)
    return nullptr;
  handle = mono_gchandle_new(font, 1);
  return handle ? font : nullptr;
}

bool retain_pui_widget(MonoObject *object, void *) {
  if (!object || !mono_gchandle_new)
    return false;
  const uint32_t handle = mono_gchandle_new(object, 1);
  if (!handle)
    return false;
  s_widget_handles.push_back(handle);
  return true;
}

void release_widgets() {
  if (mono_gchandle_free) {
    for (uint32_t handle : s_widget_handles) {
      AniketosUI::Pui::Disown(AniketosUI::Reflect::Target(handle));
      mono_gchandle_free(handle);
    }
  }
  s_widget_handles.clear();
  AniketosUI::Pui::ForgetAll();
}

void release_widget(MonoObject *widget) {
  if (!widget)
    return;
  AniketosUI::Pui::Remove(s_pui, widget);
  AniketosUI::Pui::Disown(widget);
  if (!mono_gchandle_free)
    return;
  for (auto it = s_widget_handles.begin(); it != s_widget_handles.end();) {
    if (AniketosUI::Reflect::Target(*it) == widget) {
      mono_gchandle_free(*it);
      it = s_widget_handles.erase(it);
    } else {
      ++it;
    }
  }
}

MonoClass *cls(MonoObject *object) {
  return object && mono_object_get_class ? mono_object_get_class(object)
                                         : nullptr;
}

AniketosUI::Pui::Runtime pui_for(MonoObject *object) {
  MonoClass *klass = cls(object);
  if (!klass || klass == s_pui.label || klass == s_pui.panel ||
      klass == s_pui.image_box)
    return s_pui;
  AniketosUI::Pui::Runtime runtime = s_pui;
  runtime.label = klass;
  runtime.panel = klass;
  runtime.image_box = klass;
  return runtime;
}

void remove_named(MonoObject *root, const char *name) {
  AniketosUI::Pui::RemoveNamed(s_pui, root, name);
}

void set_color(MonoClass *klass, MonoObject *object, const char *property,
               Color color) {
  AniketosUI::Pui::SetColor(klass, object, property, color);
}

void panel_geometry(MonoObject *panel, float x, float y, float width,
                    float height) {
  AniketosUI::Pui::PanelGeometry(pui_for(panel), panel, x, y, width, height);
}

void panel_hide(MonoObject *panel) {
  AniketosUI::Pui::PanelHide(pui_for(panel), panel);
}

MonoObject *create_panel(MonoObject *parent, const char *name) {
  return AniketosUI::Pui::CreatePanel(s_pui, parent, name);
}

void label_geometry(MonoObject *label, float x, float y, float width,
                    float height) {
  AniketosUI::Pui::LabelGeometry(pui_for(label), label, x, y, width, height);
}

void image_geometry(MonoObject *image, float x, float y, float width,
                    float height, bool visible = true) {
  AniketosUI::Pui::ImageGeometry(pui_for(image), image, x, y, width, height,
                                 visible);
}

void label_text(MonoObject *label, const std::string &text) {
  AniketosUI::Pui::LabelText(pui_for(label), label, text);
}

void clear_label(MonoObject *label) {
  label_text(label, "");
  label_geometry(label, 0.0f, 0.0f, 0.0f, 0.0f);
}

#include "menu_look.inc"
#include "text_metrics.inc"
