#pragma once

const char *AniketosIconPath();
const char *UpdateManagerIconPath();
void HoldAniketosIcon();
const char *HenButtonGlyph();
const char *InternetIconPath(bool enabled);

enum class HomeEffectImage { Vignette, Edges };
const char *HomeEffectImagePath(HomeEffectImage image);
