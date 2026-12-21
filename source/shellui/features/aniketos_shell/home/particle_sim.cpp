#include "aniketos_shell/home/particle_sim.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace ParticleSim {
namespace {

constexpr float kPi = 3.14159265f;
constexpr int kLayerCount = 3;
constexpr int kPrewarmAttempts = 6;

const Preset kPresets[] = {
#include "particle_presets/group_a.inc"
#include "particle_presets/group_b.inc"
#include "particle_presets/group_c.inc"
#include "particle_presets/group_d.inc"
#include "particle_presets/group_e.inc"
#include "particle_presets/group_f.inc"
#include "particle_presets/group_g.inc"
};

template <typename T, int N>
int count_filled(const T (&items)[N]) {
  int count = 0;
  while (count < N && items[count])
    ++count;
  return count;
}

float depth_speed_scale(const Particle &particle) {
  return 0.45f + 0.55f * particle.depth;
}

void place_particle(Particle &particle, const Layer &layer, Random &random,
                    float width, float height) {
  const float outside = particle.size * 0.5f;
  switch (layer.area) {
  case Area::Screen:
    particle.x = random.between(0, width);
    particle.y = random.between(0, height);
    break;
  case Area::Top:
    particle.x = random.between(0, width);
    particle.y = -outside;
    break;
  case Area::Bottom:
    particle.x = random.between(0, width);
    particle.y = height + outside;
    break;
  case Area::Left:
    particle.x = -outside;
    particle.y = random.between(0, height);
    break;
  case Area::Right:
    particle.x = width + outside;
    particle.y = random.between(0, height);
    break;
  case Area::Box:
    particle.x = random.between(layer.x0, layer.x1) * width;
    particle.y = random.between(layer.y0, layer.y1) * height;
    break;
  }
}

bool is_on_screen(const Particle &particle, float width, float height) {
  const float margin = particle.size + 4.0f;
  return particle.x > -margin && particle.x < width + margin &&
         particle.y > -margin && particle.y < height + margin;
}

uint8_t pick_texture(const Layer &layer, Random &random) {
  const int count = std::max(1, count_filled(layer.textures));
  const int index = static_cast<int>(random.next() * count);
  return static_cast<uint8_t>(std::min(count - 1, index));
}

uint32_t pick_color(const Layer &layer, Random &random) {
  const int count = count_filled(layer.colors);
  if (count == 0)
    return 0xffffff;
  const int index = static_cast<int>(random.next() * count);
  return layer.colors[std::min(count - 1, index)];
}

void prewarm_particle(Particle &particle, const Layer &layer, Random &random,
                      float width, float height) {
  const float origin_x = particle.x;
  const float origin_y = particle.y;
  const float origin_vx = particle.vx;
  const float origin_vy = particle.vy;
  const float scale = depth_speed_scale(particle);
  const float gravity_x = layer.gravity_x * scale;
  const float gravity_y = layer.gravity_y * scale;
  for (int attempt = 0; attempt < kPrewarmAttempts; ++attempt) {
    const float age = random.between(0, particle.life);
    particle.x = origin_x + origin_vx * age + 0.5f * gravity_x * age * age;
    particle.y = origin_y + origin_vy * age + 0.5f * gravity_y * age * age;
    if (is_on_screen(particle, width, height)) {
      particle.age = age;
      particle.vx = origin_vx + gravity_x * age;
      particle.vy = origin_vy + gravity_y * age;
      return;
    }
  }
  particle.x = origin_x;
  particle.y = origin_y;
}

float hue_from_rgb(float r, float g, float b, float high, float chroma) {
  if (high == r)
    return 60.0f * std::fmod((g - b) / chroma + 6.0f, 6.0f);
  if (high == g)
    return 60.0f * ((b - r) / chroma + 2.0f);
  return 60.0f * ((r - g) / chroma + 4.0f);
}

uint32_t rgb_from_hsv(float hue, float saturation, float value) {
  const float chroma = value * saturation;
  const float secondary =
      chroma * (1.0f - std::fabs(std::fmod(hue / 60.0f, 2.0f) - 1.0f));
  const float offset = value - chroma;
  float channels[3] = {};
  switch (static_cast<int>(hue / 60.0f) % 6) {
  case 0:
    channels[0] = chroma;
    channels[1] = secondary;
    break;
  case 1:
    channels[0] = secondary;
    channels[1] = chroma;
    break;
  case 2:
    channels[1] = chroma;
    channels[2] = secondary;
    break;
  case 3:
    channels[1] = secondary;
    channels[2] = chroma;
    break;
  case 4:
    channels[0] = secondary;
    channels[2] = chroma;
    break;
  default:
    channels[0] = chroma;
    channels[2] = secondary;
    break;
  }
  uint32_t rgb = 0;
  for (float channel : channels)
    rgb = (rgb << 8) |
          static_cast<uint32_t>(std::lround((channel + offset) * 255.0f));
  return rgb;
}

}

float Random::next() {
  state ^= state << 13;
  state ^= state >> 17;
  state ^= state << 5;
  return static_cast<float>(state & 0xffffff) / 16777216.0f;
}

int PresetCount() {
  return static_cast<int>(sizeof(kPresets) / sizeof(kPresets[0]));
}

const Preset &PresetAt(int index) {
  return kPresets[std::clamp(index, 0, PresetCount() - 1)];
}

int LayerFor(const Preset &preset, int index, int count) {
  const float at = (static_cast<float>(index) + 0.5f) /
                   static_cast<float>(std::max(count, 1));
  float total = 0;
  int last = 0;
  for (int layer = 0; layer < kLayerCount && preset.layers[layer].share > 0;
       ++layer) {
    total += preset.layers[layer].share;
    last = layer;
    if (at < total)
      return layer;
  }
  return last;
}

void Spawn(Particle &particle, const Preset &preset, int layer_index,
           Random &random, float width, float height, bool prewarm) {
  const Layer &layer = preset.layers[layer_index];
  particle.layer = static_cast<uint8_t>(layer_index);
  particle.texture = pick_texture(layer, random);
  particle.color = pick_color(layer, random);
  particle.depth = std::pow(random.next(), std::max(layer.depth_power, 0.1f));
  const float depth = particle.depth;
  particle.size = layer.size_min + (layer.size_max - layer.size_min) * depth;
  particle.peak =
      layer.opacity_min + (layer.opacity_max - layer.opacity_min) * depth;
  const float heading =
      (layer.direction + random.between(-layer.spread, layer.spread)) * kPi /
      180.0f;
  const float speed = random.between(layer.speed_min, layer.speed_max) *
                      depth_speed_scale(particle);
  particle.vx = std::cos(heading) * speed;
  particle.vy = std::sin(heading) * speed;
  particle.sway_x = -std::sin(heading);
  particle.sway_y = std::cos(heading);
  particle.sway_phase = random.between(0, 2 * kPi);
  particle.sway_hz = layer.sway_hz * random.between(0.7f, 1.3f);
  particle.twinkle_phase = random.between(0, 2 * kPi);
  particle.twinkle_hz = layer.twinkle_hz * random.between(0.6f, 1.4f);
  const bool turns = layer.spin_min != 0 || layer.spin_max != 0;
  particle.turn = turns ? random.between(0, 360) : 0;
  particle.angle = particle.turn;
  particle.spin = random.between(layer.spin_min, layer.spin_max) *
                  (random.next() < 0.5f ? -1.0f : 1.0f);
  particle.life = random.between(layer.life_min, layer.life_max);
  particle.age = 0;
  place_particle(particle, layer, random, width, height);
  if (prewarm)
    prewarm_particle(particle, layer, random, width, height);
}

bool Step(Particle &particle, const Preset &preset, float seconds, float width,
          float height) {
  const Layer &layer = preset.layers[particle.layer];
  const float scale = depth_speed_scale(particle);
  particle.age += seconds;
  particle.vx += layer.gravity_x * scale * seconds;
  particle.vy += layer.gravity_y * scale * seconds;
  particle.sway_phase += 2 * kPi * particle.sway_hz * seconds;
  const float sway = layer.sway * scale * std::sin(particle.sway_phase);
  particle.x += (particle.vx + particle.sway_x * sway) * seconds;
  particle.y += (particle.vy + particle.sway_y * sway) * seconds;
  particle.twinkle_phase += 2 * kPi * particle.twinkle_hz * seconds;
  particle.turn = std::fmod(particle.turn + particle.spin * seconds, 360.0f);
  const float base_angle =
      layer.align ? std::atan2(particle.vy, particle.vx) * 180.0f / kPi
                  : particle.turn;
  particle.angle = base_angle + layer.rock * std::sin(particle.sway_phase);
  return particle.age < particle.life &&
         is_on_screen(particle, width, height);
}

float Opacity(const Particle &particle, const Preset &preset) {
  const Layer &layer = preset.layers[particle.layer];
  const float fade_in =
      layer.fade_in > 0 ? std::min(1.0f, particle.age / layer.fade_in) : 1.0f;
  const float fade_out =
      layer.fade_out > 0
          ? std::min(1.0f, (particle.life - particle.age) / layer.fade_out)
          : 1.0f;
  const float twinkle =
      layer.twinkle *
      (0.5f + 0.5f * std::sin(particle.twinkle_phase));
  return particle.peak * std::max(0.0f, std::min(fade_in, fade_out)) *
         (1.0f - twinkle);
}

uint32_t ShiftHue(uint32_t rgb, int degrees) {
  degrees = ((degrees % 360) + 360) % 360;
  if (degrees == 0)
    return rgb;
  const float r = ((rgb >> 16) & 255) / 255.0f;
  const float g = ((rgb >> 8) & 255) / 255.0f;
  const float b = (rgb & 255) / 255.0f;
  const float high = std::max({r, g, b});
  const float low = std::min({r, g, b});
  const float chroma = high - low;
  float hue = 0;
  float saturation = high > 0 ? chroma / high : 0;
  if (saturation < 0.12f) {
    hue = static_cast<float>(degrees);
    saturation = 0.45f;
  } else {
    hue = std::fmod(hue_from_rgb(r, g, b, high, chroma) +
                        static_cast<float>(degrees),
                    360.0f);
  }
  return rgb_from_hsv(hue, saturation, high);
}

std::string PresetJson(const Preset &preset) {
  static const char *const kAreaNames[] = {"screen", "top",  "bottom",
                                           "left",   "right", "box"};
  std::string json =
      "{\"key\":\"" + std::string(preset.key) + "\",\"layers\":[";
  char buffer[64];
  const auto append_number = [&](const char *name, float value) {
    std::snprintf(buffer, sizeof(buffer), "\"%s\":%.9g,", name, value);
    json += buffer;
  };
  for (int index = 0; index < kLayerCount && preset.layers[index].share > 0;
       ++index) {
    const Layer &layer = preset.layers[index];
    json += index ? ",{" : "{";
    append_number("share", layer.share);
    json += "\"textures\":[";
    for (int texture = 0; texture < count_filled(layer.textures); ++texture)
      json += (texture ? ",\"" : "\"") +
              std::string(layer.textures[texture]) + "\"";
    json += "],\"colors\":[";
    for (int color = 0; color < count_filled(layer.colors); ++color) {
      std::snprintf(buffer, sizeof(buffer), "%s%u", color ? "," : "",
                    static_cast<unsigned>(layer.colors[color]));
      json += buffer;
    }
    json += "],\"area\":\"" +
            std::string(kAreaNames[static_cast<int>(layer.area)]) + "\",";
    append_number("x0", layer.x0);
    append_number("y0", layer.y0);
    append_number("x1", layer.x1);
    append_number("y1", layer.y1);
    append_number("direction", layer.direction);
    append_number("spread", layer.spread);
    append_number("speed_min", layer.speed_min);
    append_number("speed_max", layer.speed_max);
    append_number("gravity_x", layer.gravity_x);
    append_number("gravity_y", layer.gravity_y);
    append_number("sway", layer.sway);
    append_number("sway_hz", layer.sway_hz);
    append_number("size_min", layer.size_min);
    append_number("size_max", layer.size_max);
    append_number("opacity_min", layer.opacity_min);
    append_number("opacity_max", layer.opacity_max);
    append_number("twinkle", layer.twinkle);
    append_number("twinkle_hz", layer.twinkle_hz);
    append_number("life_min", layer.life_min);
    append_number("life_max", layer.life_max);
    append_number("fade_in", layer.fade_in);
    append_number("fade_out", layer.fade_out);
    append_number("spin_min", layer.spin_min);
    append_number("spin_max", layer.spin_max);
    append_number("rock", layer.rock);
    append_number("depth_power", layer.depth_power);
    json += std::string("\"additive\":") + (layer.additive ? "true" : "false") +
            ",\"align\":" + (layer.align ? "true" : "false") + "}";
  }
  return json + "]}";
}

}
