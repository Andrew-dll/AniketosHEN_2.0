#include "aniketos_theme/theme_manager.hpp"
#include "aniketos_theme/customization.hpp"

#include "external_symbols.hpp"
#include "aniketos_shell/core/host_scene.hpp"
#include "aniketos_theme/animation.hpp"
#include "aniketos_theme/color.hpp"
#include "aniketos_theme/global_theme.hpp"
#include "aniketos_theme/shell_background.hpp"
#include "aniketos_theme/theme_config.hpp"
#include "aniketos_theme/clock/shell_clock.hpp"
#include "aniketos_ui/monotonic_clock.hpp"
#include <aniketos/settings.hpp>

#include <cstdint>
#include <string>

namespace AniketosTheme {
namespace {

constexpr unsigned kInitialRetryFrames = 60;
constexpr unsigned kContextPollFrames = 120;
constexpr uint64_t kAnimationFrameMs = 50;
constexpr uint64_t kHomeReturnClearMs = 2000;
constexpr uint64_t kUnsetDrawnColor = ~uint64_t{0};
unsigned s_context_poll_frames = kInitialRetryFrames;
uintptr_t s_applied_layer = 0;
bool s_apply_requested = false;
bool s_restore_requested = false;
bool s_custom_was_applied = false;
AnimationMode s_animation_mode = AnimationMode::Static;
uint64_t s_animation_started_ms = 0;
uint64_t s_last_animation_frame_ms = 0;
uint64_t s_drawn_color = kUnsetDrawnColor;
int s_applied_particle_mode = -1;
bool s_image_was_applied = false;
std::string s_applied_image_path;
int s_applied_image_transition = -1;
bool s_force_home_initialized = false;
bool s_applied_force_home = false;
bool s_wave_was_applied = false;
bool s_home_was_visible = false;
uint64_t s_force_home_until_ms = 0;
uint64_t s_last_home_clear_ms = 0;

bool wave_setting() {
  return CustomizationOn() && g_settings.shell_background_wave_enabled;
}

bool force_home_setting() {
  return CustomizationOn() && g_settings.shell_background_force_home;
}

void forget_applied_image() {
  s_image_was_applied = false;
  s_applied_image_path.clear();
  s_applied_image_transition = -1;
}

void apply_requested_state(const ThemeConfig &config, uint64_t now_ms,
                           bool animation_frame) {
  if (!config.enabled) {
    if (s_restore_requested || s_custom_was_applied) {
      if (!NativeShellBackground::RestoreOriginal())
        return;
      s_custom_was_applied = false;
      s_drawn_color = kUnsetDrawnColor;
    }
  } else if (NativeShellBackground::ColorsSupported()) {
    RGB base = config.base;
    RGB glow = config.glow;
    if (GlobalTheme::OwnsLook()) {
      glow = GlobalTheme::Color(now_ms);
      base = {glow.r * 0.067f, glow.g * 0.067f, glow.b * 0.067f};
    } else if (config.animation != AnimationMode::Static) {
      if (!s_animation_started_ms)
        s_animation_started_ms = now_ms;
      const float elapsed =
          static_cast<float>(now_ms - s_animation_started_ms) / 1000.0f;
      const AnimationFrame frame = EvaluateAnimation(config, elapsed);
      base = frame.base;
      glow = frame.glow;
    }
    const uint64_t drawn =
        (static_cast<uint64_t>(RGBBytes(base)) << 24) | RGBBytes(glow);
    if (animation_frame && drawn == s_drawn_color)
      return;
    if (!NativeShellBackground::Apply(base, glow, config.glow_intensity,
                                      !animation_frame))
      return;
    s_drawn_color = drawn;
    s_custom_was_applied = true;
  }
  if (animation_frame)
    return;

  const NativeShellBackground::ParticleMode requested_particles =
      wave_setting() ? NativeShellBackground::ParticleMode::Off
                     : config.particles;
  const int particle_mode = static_cast<int>(requested_particles);
  if (particle_mode != s_applied_particle_mode) {
    if (!NativeShellBackground::SetParticles(requested_particles))
      return;
    s_applied_particle_mode = particle_mode;
  }

  const int transition = static_cast<int>(config.image_transition);
  if (config.image_enabled) {
    if (!s_image_was_applied || config.image_path != s_applied_image_path ||
        transition != s_applied_image_transition) {
      if (!NativeShellBackground::ApplyImage(config.image_path,
                                             config.image_transition))
        return;
      s_image_was_applied = true;
      s_applied_image_path = config.image_path;
      s_applied_image_transition = transition;
    }
  } else if (!wave_setting()) {
    NativeShellBackground::DisableImageOverride();
    if (s_image_was_applied || s_restore_requested) {
      if (!NativeShellBackground::ClearImage())
        return;
      forget_applied_image();
    }
  }

  s_restore_requested = false;
  s_apply_requested = false;
  s_applied_layer = NativeShellBackground::LayerIdentity();
}

}

void Tick() {
  if (!Root_Domain)
    return;
  const uint64_t now_ms = AniketosUI::MonotonicMs();
  const ThemeConfig config = ConfigFromSettings(g_settings);
  if (config.animation != s_animation_mode) {
    s_animation_mode = config.animation;
    s_animation_started_ms = now_ms;
    s_last_animation_frame_ms = 0;
  }

  const bool animation_active =
      config.enabled && NativeShellBackground::ColorsSupported() &&
      (config.animation != AnimationMode::Static ||
       GlobalTheme::LookAnimated());
  const bool animation_due =
      animation_active &&
      (!s_last_animation_frame_ms ||
       now_ms - s_last_animation_frame_ms >= kAnimationFrameMs) &&
      AniketosShell::CurrentFocusLayer() != AniketosShell::FocusLayer::Game;
  const bool wave_active = wave_setting();
  const bool force_home = force_home_setting() || wave_active;
  float home_opacity = 0.0f;
  const bool home_visible =
      force_home && ShellClock::GetNativeClockOpacity(&home_opacity) &&
      home_opacity > 0.5f;
  if (home_visible && !s_home_was_visible)
    s_force_home_until_ms = now_ms + kHomeReturnClearMs;
  s_home_was_visible = home_visible;
  const bool home_clear_due =
      force_home && home_visible && now_ms < s_force_home_until_ms &&
      now_ms - s_last_home_clear_ms >= 250;
  const bool context_due =
      ++s_context_poll_frames >=
      (NativeShellBackground::IsResolved() ? kContextPollFrames
                                           : kInitialRetryFrames);
  if (!context_due && !animation_due && !s_apply_requested &&
      !s_restore_requested && !home_clear_due)
    return;
  if (context_due)
    s_context_poll_frames = 0;
  if (!NativeShellBackground::Resolve())
    return;
  const uintptr_t layer = NativeShellBackground::LayerIdentity();
  const bool context_changed = layer != s_applied_layer;
  if (context_changed)
    s_apply_requested = true;
  if (!s_force_home_initialized || force_home != s_applied_force_home ||
      (context_changed && force_home) || home_clear_due) {
    if (home_clear_due)
      s_last_home_clear_ms = now_ms;
    if (!NativeShellBackground::SetForceHomeBackground(force_home))
      return;
    s_applied_force_home = force_home;
    s_force_home_initialized = true;
  }
  if (context_due) {
    const NativeShellBackground::ParticleMode particles =
        wave_active ? NativeShellBackground::ParticleMode::Off
                    : config.particles;
    if (static_cast<int>(particles) != s_applied_particle_mode &&
        NativeShellBackground::SetParticles(particles))
      s_applied_particle_mode = static_cast<int>(particles);
  }
  if (!wave_active && s_wave_was_applied) {
    NativeShellBackground::RestoreStockWave();
    s_wave_was_applied = false;
    s_applied_particle_mode = -1;
    s_apply_requested = true;
  }
  if (wave_active &&
      (!s_wave_was_applied || context_changed || s_apply_requested))
    s_wave_was_applied =
        NativeShellBackground::ShowStockWave() || s_wave_was_applied;
  const bool custom_background_requested =
      config.enabled || config.image_enabled ||
      config.particles != NativeShellBackground::ParticleMode::Default ||
      force_home || wave_active;
  if (animation_due)
    s_last_animation_frame_ms = now_ms;
  if (s_apply_requested || s_restore_requested ||
      (context_changed && custom_background_requested)) {
    if (context_changed) {
      s_applied_particle_mode = -1;
      forget_applied_image();
    }
    apply_requested_state(config, now_ms, false);
  } else if (animation_due) {
    apply_requested_state(config, now_ms, true);
  } else if (context_changed) {
    s_applied_layer = layer;
  }
}

void RequestApply() { s_apply_requested = true; }

void RequestRestore() {
  s_restore_requested = true;
  s_apply_requested = true;
}

}
