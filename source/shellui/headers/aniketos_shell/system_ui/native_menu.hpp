#pragma once

#include <string>
#include <vector>

#include "external_symbols.hpp"

namespace SystemDialogs {

struct NativeMenuItem {
  enum class Kind { Button, Switch, Slider, Choice };
  Kind kind = Kind::Button;
  std::string title;
  std::string value;
  std::string description;
  std::string icon;
  bool enabled = true;
  bool on = false;
  float number = 0;
  float minimum = 0;
  float maximum = 1;
  float step = 1;
  std::vector<std::string> choices;
  int chosen = 0;
};

struct NativeMenuPlacement {
  bool left = false;
  float margin = 96.0f;
  float min_width = 720.0f;
};

bool OpenNativeMenu(const std::vector<NativeMenuItem> &items,
                    const std::string &header, int focus = 0,
                    std::string *failure = nullptr, MonoObject *scene = nullptr,
                    const NativeMenuPlacement &placement = {});

enum class NativeMenuEvent { None, Selected, Closed };

NativeMenuEvent PollNativeMenu(int *index);
bool NativeMenuSwitch(int index, bool *value);
bool NativeMenuSlider(int index, float *value);
bool NativeMenuChoice(int index, int *chosen);
void CloseNativeMenu();

}
