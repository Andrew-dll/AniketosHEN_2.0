#pragma once

#include <string>

struct MonoImage;
struct MonoObject;

namespace AniketosTheme::IconColor {

void Install(MonoImage *pui);
void Tick();
void RequestApply();

bool TokenIsIcon(const std::string &key);
bool TintIconToken(float *r, float *g, float *b);
void MenuIconSet(MonoObject *row);

}
