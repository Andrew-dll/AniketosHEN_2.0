#pragma once

#include "aniketos_theme/color.hpp"

#include <cstdint>

namespace AniketosTheme::NativeShellBackground {

enum class ParticleMode : int {
  Default = 0,
  Off,
  Count,
};

constexpr ParticleMode ParticleModeFromSetting(int value) {
  return value == 1 || value == 3 ? ParticleMode::Off : ParticleMode::Default;
}

enum class ImageTransition : int {
  Ripple = 0,
  SlideLeft,
  SlideRight,
  Fade,
  RippleBack,
  Count,
};

bool Resolve();
bool IsResolved();
uintptr_t LayerIdentity();
bool ColorsSupported();

bool Apply(const RGB &base, const RGB &glow, float glow_intensity,
           bool log_change = true);
bool SetParticles(ParticleMode mode);
bool ShowStockWave();
void RestoreStockWave();
bool ApplyImage(const char *path, ImageTransition transition);
bool SetForceHomeBackground(bool enabled);
void DisableImageOverride();
bool ClearImage();
bool RestoreOriginal();

constexpr int ParticleModeCount() {
  return static_cast<int>(ParticleMode::Count);
}
constexpr int ImageTransitionCount() {
  return static_cast<int>(ImageTransition::Count);
}
const char *ParticleModeName(ParticleMode mode);

}
