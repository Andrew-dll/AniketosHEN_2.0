#include <aniketos/kbm_names.hpp>

#include <stdio.h>
#include <string.h>
#include <strings.h>

namespace aniketos::kbm {
namespace {

struct KeyName {
  uint8_t usage;
  const char *token;
  const char *display;
};

constexpr KeyName kKeys[] = {
    {0x04, "A", "A"}, {0x05, "B", "B"}, {0x06, "C", "C"}, {0x07, "D", "D"},
    {0x08, "E", "E"}, {0x09, "F", "F"}, {0x0a, "G", "G"}, {0x0b, "H", "H"},
    {0x0c, "I", "I"}, {0x0d, "J", "J"}, {0x0e, "K", "K"}, {0x0f, "L", "L"},
    {0x10, "M", "M"}, {0x11, "N", "N"}, {0x12, "O", "O"}, {0x13, "P", "P"},
    {0x14, "Q", "Q"}, {0x15, "R", "R"}, {0x16, "S", "S"}, {0x17, "T", "T"},
    {0x18, "U", "U"}, {0x19, "V", "V"}, {0x1a, "W", "W"}, {0x1b, "X", "X"},
    {0x1c, "Y", "Y"}, {0x1d, "Z", "Z"},
    {0x1e, "1", "1"}, {0x1f, "2", "2"}, {0x20, "3", "3"}, {0x21, "4", "4"},
    {0x22, "5", "5"}, {0x23, "6", "6"}, {0x24, "7", "7"}, {0x25, "8", "8"},
    {0x26, "9", "9"}, {0x27, "0", "0"},
    {0x28, "Enter", "Enter"}, {0x29, "Escape", "Esc"},
    {0x2a, "Backspace", "Backspace"}, {0x2b, "Tab", "Tab"},
    {0x2c, "Space", "Space"}, {0x2d, "Minus", "-"}, {0x2e, "Equal", "="},
    {0x2f, "LBracket", "["}, {0x30, "RBracket", "]"},
    {0x31, "Backslash", "\\"}, {0x32, "NonUSHash", "#"},
    {0x33, "Semicolon", ";"}, {0x34, "Quote", "'"}, {0x35, "Grave", "`"},
    {0x36, "Comma", ","}, {0x37, "Period", "."}, {0x38, "Slash", "/"},
    {0x39, "CapsLock", "Caps Lock"},
    {0x3a, "F1", "F1"}, {0x3b, "F2", "F2"}, {0x3c, "F3", "F3"},
    {0x3d, "F4", "F4"}, {0x3e, "F5", "F5"}, {0x3f, "F6", "F6"},
    {0x40, "F7", "F7"}, {0x41, "F8", "F8"}, {0x42, "F9", "F9"},
    {0x43, "F10", "F10"}, {0x44, "F11", "F11"}, {0x45, "F12", "F12"},
    {0x46, "PrintScreen", "Print Screen"}, {0x47, "ScrollLock", "Scroll Lock"},
    {0x48, "Pause", "Pause"}, {0x49, "Insert", "Insert"},
    {0x4a, "Home", "Home"}, {0x4b, "PageUp", "Page Up"},
    {0x4c, "Delete", "Delete"}, {0x4d, "End", "End"},
    {0x4e, "PageDown", "Page Down"}, {0x4f, "Right", "Right arrow"},
    {0x50, "Left", "Left arrow"}, {0x51, "Down", "Down arrow"},
    {0x52, "Up", "Up arrow"}, {0x53, "NumLock", "Num Lock"},
    {0x54, "KPDivide", "Numpad /"}, {0x55, "KPMultiply", "Numpad *"},
    {0x56, "KPMinus", "Numpad -"}, {0x57, "KPPlus", "Numpad +"},
    {0x58, "KPEnter", "Numpad Enter"},
    {0x59, "KP1", "Numpad 1"}, {0x5a, "KP2", "Numpad 2"},
    {0x5b, "KP3", "Numpad 3"}, {0x5c, "KP4", "Numpad 4"},
    {0x5d, "KP5", "Numpad 5"}, {0x5e, "KP6", "Numpad 6"},
    {0x5f, "KP7", "Numpad 7"}, {0x60, "KP8", "Numpad 8"},
    {0x61, "KP9", "Numpad 9"}, {0x62, "KP0", "Numpad 0"},
    {0x63, "KPPeriod", "Numpad ."}, {0x64, "NonUSBackslash", "\\ (ISO)"},
    {0x65, "Application", "Menu"}, {0x66, "Power", "Power"},
    {0x67, "KPEqual", "Numpad ="},
    {0x68, "F13", "F13"}, {0x69, "F14", "F14"}, {0x6a, "F15", "F15"},
    {0x6b, "F16", "F16"}, {0x6c, "F17", "F17"}, {0x6d, "F18", "F18"},
    {0x6e, "F19", "F19"}, {0x6f, "F20", "F20"}, {0x70, "F21", "F21"},
    {0x71, "F22", "F22"}, {0x72, "F23", "F23"}, {0x73, "F24", "F24"},
    {0x7f, "Mute", "Mute"}, {0x80, "VolumeUp", "Volume up"},
    {0x81, "VolumeDown", "Volume down"}, {0x85, "KPComma", "Numpad ,"},
    {0x87, "Ro", "Ro"}, {0x88, "Kana", "Katakana/Hiragana"},
    {0x89, "Yen", "Yen"}, {0x8a, "Henkan", "Henkan"},
    {0x8b, "Muhenkan", "Muhenkan"}, {0x90, "Lang1", "Hangul"},
    {0x91, "Lang2", "Hanja"},
    {0xe0, "LCtrl", "Left Ctrl"}, {0xe1, "LShift", "Left Shift"},
    {0xe2, "LAlt", "Left Alt"}, {0xe3, "LGui", "Left Win"},
    {0xe4, "RCtrl", "Right Ctrl"}, {0xe5, "RShift", "Right Shift"},
    {0xe6, "RAlt", "Right Alt"}, {0xe7, "RGui", "Right Win"},
};

struct IdName {
  Input id;
  const char *token;
  const char *display;
};

constexpr IdName kMouseInputs[] = {
    {kMouseLeft, "mouse:left", "Left mouse button"},
    {kMouseRight, "mouse:right", "Right mouse button"},
    {kMouseMiddle, "mouse:middle", "Middle mouse button"},
    {kMouseBack, "mouse:back", "Mouse back"},
    {kMouseForward, "mouse:forward", "Mouse forward"},
    {0x0105, "mouse:6", "Mouse button 6"},
    {0x0106, "mouse:7", "Mouse button 7"},
    {0x0107, "mouse:8", "Mouse button 8"},
    {kWheelUp, "wheel:up", "Wheel up"},
    {kWheelDown, "wheel:down", "Wheel down"},
    {kWheelLeft, "wheel:left", "Wheel left"},
    {kWheelRight, "wheel:right", "Wheel right"},
    {kMouseMoveRight, "move:right", "Mouse moves right"},
    {kMouseMoveLeft, "move:left", "Mouse moves left"},
    {kMouseMoveDown, "move:down", "Mouse moves down"},
    {kMouseMoveUp, "move:up", "Mouse moves up"},
};

struct ButtonName {
  uint32_t bit;
  const char *token;
};

constexpr ButtonName kButtons[] = {
    {kPadCross, "cross"},     {kPadCircle, "circle"},
    {kPadSquare, "square"},   {kPadTriangle, "triangle"},
    {kPadL1, "l1"},           {kPadR1, "r1"},
    {kPadL2, "l2"},           {kPadR2, "r2"},
    {kPadL3, "l3"},           {kPadR3, "r3"},
    {kPadOptions, "options"}, {kPadTouchpad, "touchpad"},
    {kPadUp, "up"},           {kPadDown, "down"},
    {kPadLeft, "left"},       {kPadRight, "right"},
};

struct AxisName {
  uint8_t axis;
  int sign;
  const char *token;
};

constexpr AxisName kAxes[] = {
    {kAxisLX, -1, "axis:lx-"}, {kAxisLX, +1, "axis:lx+"},
    {kAxisLY, -1, "axis:ly-"}, {kAxisLY, +1, "axis:ly+"},
    {kAxisRX, -1, "axis:rx-"}, {kAxisRX, +1, "axis:rx+"},
    {kAxisRY, -1, "axis:ry-"}, {kAxisRY, +1, "axis:ry+"},
};

constexpr const char *kGestureNames[] = {"press", "tap", "long", "double",
                                         "release"};
constexpr const char *kModeNames[] = {"hold", "toggle", "turbo", "pulse"};
constexpr const char *kMouseModeNames[] = {"off", "velocity", "position"};
constexpr const char *kDeadzoneNames[] = {"circular", "square"};
constexpr const char *kOpposingNames[] = {"last", "neutral", "first"};

bool StripPrefix(const char *text, const char *prefix, const char **rest) {
  const size_t length = strlen(prefix);
  if (strncasecmp(text, prefix, length) != 0) return false;
  *rest = text + length;
  return true;
}

int HexValue(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

bool ParseKeyHex(const char *text, Input *out) {
  if (text[0] != '0' || (text[1] != 'x' && text[1] != 'X') || !text[2])
    return false;
  unsigned value = 0;
  for (const char *p = text + 2; *p; ++p) {
    const int digit = HexValue(*p);
    if (digit < 0) return false;
    value = (value << 4) | unsigned(digit);
    if (value > kKeyLast) return false;
  }
  if (value < kKeyFirst) return false;
  *out = static_cast<Input>(value);
  return true;
}

template <typename E, size_t N>
bool ParseEnum(const char *name, const char *const (&names)[N], E *out) {
  if (!name || !out) return false;
  for (size_t i = 0; i < N; ++i) {
    if (strcasecmp(name, names[i]) == 0) {
      *out = static_cast<E>(i);
      return true;
    }
  }
  return false;
}

template <size_t N>
const char *EnumName(size_t index, const char *const (&names)[N]) {
  return index < N ? names[index] : "";
}

}

std::string InputName(Input input) {
  if (input >= kKeyFirst && input <= kKeyLast) {
    for (const KeyName &key : kKeys)
      if (key.usage == input) return std::string("key:") + key.token;
    char buffer[16];
    snprintf(buffer, sizeof(buffer), "key:0x%02x", unsigned(input));
    return buffer;
  }
  for (const IdName &mouse : kMouseInputs)
    if (mouse.id == input) return mouse.token;
  return "";
}

bool ParseInput(const char *name, Input *out) {
  if (!name || !out) return false;
  const char *rest = nullptr;
  if (StripPrefix(name, "key:", &rest)) {
    if (ParseKeyHex(rest, out)) return true;
    for (const KeyName &key : kKeys) {
      if (strcasecmp(rest, key.token) == 0) {
        *out = key.usage;
        return true;
      }
    }
    return false;
  }
  for (const IdName &mouse : kMouseInputs) {
    if (strcasecmp(name, mouse.token) == 0) {
      *out = mouse.id;
      return true;
    }
  }
  return false;
}

std::string InputDisplayName(Input input) {
  if (input >= kKeyFirst && input <= kKeyLast) {
    for (const KeyName &key : kKeys)
      if (key.usage == input) return key.display;
    char buffer[16];
    snprintf(buffer, sizeof(buffer), "Key 0x%02x", unsigned(input));
    return buffer;
  }
  for (const IdName &mouse : kMouseInputs)
    if (mouse.id == input) return mouse.display;
  return "";
}

std::string ButtonsName(uint32_t mask) {
  std::string result;
  for (const ButtonName &button : kButtons) {
    if (!(mask & button.bit)) continue;
    if (!result.empty()) result += '+';
    result += button.token;
  }
  return result;
}

bool ParseButtons(const char *names, uint32_t *out) {
  if (!names || !out || !*names) return false;
  uint32_t mask = 0;
  for (const char *p = names;;) {
    const char *separator = strchr(p, '+');
    const size_t length =
        separator ? static_cast<size_t>(separator - p) : strlen(p);
    bool matched = false;
    for (const ButtonName &button : kButtons) {
      if (strlen(button.token) == length &&
          strncasecmp(p, button.token, length) == 0) {
        mask |= button.bit;
        matched = true;
        break;
      }
    }
    if (!matched) return false;
    if (!separator) break;
    p = separator + 1;
    if (!*p) return false;
  }
  *out = mask;
  return true;
}

std::string OutputName(const OutputDef &output) {
  switch (output.kind) {
  case OutputKind::None: return "none";
  case OutputKind::Button: return "pad:" + ButtonsName(output.buttons);
  case OutputKind::AxisDirection:
    for (const AxisName &axis : kAxes) {
      if (axis.axis == output.axis &&
          (axis.sign < 0) == (output.value < 0))
        return axis.token;
    }
    return "";
  case OutputKind::Trigger:
    return output.trigger == kTriggerL2 ? "trigger:l2" : "trigger:r2";
  case OutputKind::LayerHold: return "layer:hold";
  case OutputKind::LayerToggle: return "layer:toggle";
  case OutputKind::Macro: return "macro";
  case OutputKind::StickScale:
    return output.axis ? "scale:right" : "scale:left";
  case OutputKind::MappingToggle: return "suspend";
  }
  return "";
}

bool ParseOutput(const char *name, OutputDef *out) {
  if (!name || !out) return false;
  OutputDef output;
  const char *rest = nullptr;
  if (strcasecmp(name, "none") == 0) {
    output.kind = OutputKind::None;
  } else if (StripPrefix(name, "pad:", &rest)) {
    if (!ParseButtons(rest, &output.buttons)) return false;
    output.kind = OutputKind::Button;
  } else if (StripPrefix(name, "trigger:", &rest)) {
    if (strcasecmp(rest, "l2") == 0)
      output.trigger = kTriggerL2;
    else if (strcasecmp(rest, "r2") == 0)
      output.trigger = kTriggerR2;
    else
      return false;
    output.kind = OutputKind::Trigger;
    output.value = 32767;
  } else if (strcasecmp(name, "layer:hold") == 0) {
    output.kind = OutputKind::LayerHold;
  } else if (strcasecmp(name, "layer:toggle") == 0) {
    output.kind = OutputKind::LayerToggle;
  } else if (strcasecmp(name, "macro") == 0) {
    output.kind = OutputKind::Macro;
  } else if (strcasecmp(name, "scale:left") == 0 ||
             strcasecmp(name, "scale:right") == 0) {
    output.kind = OutputKind::StickScale;
    output.axis = strcasecmp(name, "scale:right") == 0;
    output.value = 16384;
  } else if (strcasecmp(name, "suspend") == 0) {
    output.kind = OutputKind::MappingToggle;
  } else {
    bool matched = false;
    for (const AxisName &axis : kAxes) {
      if (strcasecmp(name, axis.token) == 0) {
        output.kind = OutputKind::AxisDirection;
        output.axis = axis.axis;
        output.value = static_cast<int16_t>(axis.sign * 32767);
        matched = true;
        break;
      }
    }
    if (!matched) return false;
  }
  *out = output;
  return true;
}

const char *GestureName(Gesture gesture) {
  return EnumName(static_cast<size_t>(gesture), kGestureNames);
}
bool ParseGesture(const char *name, Gesture *out) {
  return ParseEnum(name, kGestureNames, out);
}
const char *ModeName(Mode mode) {
  return EnumName(static_cast<size_t>(mode), kModeNames);
}
bool ParseMode(const char *name, Mode *out) {
  return ParseEnum(name, kModeNames, out);
}
const char *MouseModeName(MouseMode mode) {
  return EnumName(static_cast<size_t>(mode), kMouseModeNames);
}
bool ParseMouseMode(const char *name, MouseMode *out) {
  return ParseEnum(name, kMouseModeNames, out);
}
const char *DeadzoneShapeName(DeadzoneShape shape) {
  return EnumName(static_cast<size_t>(shape), kDeadzoneNames);
}
bool ParseDeadzoneShape(const char *name, DeadzoneShape *out) {
  return ParseEnum(name, kDeadzoneNames, out);
}
const char *OpposingName(Opposing opposing) {
  return EnumName(static_cast<size_t>(opposing), kOpposingNames);
}
bool ParseOpposing(const char *name, Opposing *out) {
  return ParseEnum(name, kOpposingNames, out);
}

}
