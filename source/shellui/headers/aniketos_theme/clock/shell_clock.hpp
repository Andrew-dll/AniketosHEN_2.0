#pragma once

#include "monodef.h"

#include <cstddef>
#include <string>

namespace ShellClock {

struct DateOverlayState {
  bool visible = false;
  bool wanted = false;
  std::string text;
  float opacity = 0.0f;
  float time_width = 0.0f;
  float time_center_x = 0.0f;
  float time_bottom_y = 0.0f;
  float time_text_bottom_y = 0.0f;
  bool has_global_time_geometry = false;
  int font_size = 17;
  int date_spacing = -2;
  int r = 255;
  int g = 255;
  int b = 255;
};

void Install(MonoImage *pui);
void Tick();
bool GetDateOverlayState(DateOverlayState *state);
bool GetNativeClockOpacity(float *opacity);
MonoObject *ClockSceneRoot();
void RequestRefresh();
std::string PreviewTime();
std::string PreviewDate();
std::string ScriptConfig();
void DebugSnapshot(char *out, std::size_t out_size);
void DebugDumpProperties(const char *tag);
void DebugDumpPuiImage(const char *path);

}
