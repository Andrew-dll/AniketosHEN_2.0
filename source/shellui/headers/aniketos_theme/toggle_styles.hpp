#pragma once

struct MonoImage;
struct cJSON;
struct MonoObject;
namespace AniketosUI {
struct UIColor;
}

namespace AniketosTheme::ToggleStyles {

struct NativeSwitchColors {
  float track[2][4] = {};
  float thumb[2][4] = {};
  bool track_known[2] = {};
  bool thumb_known[2] = {};
};

void Install(MonoImage *pui);

bool OnPanelBackground(MonoObject *panel, AniketosUI::UIColor &color);

void Tick();

int Current();

int Count();
const char *Name(int style);

cJSON *PreviewJson();

void ReadNativeSwitchColors(NativeSwitchColors &out);

}

