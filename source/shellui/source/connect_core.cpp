#include "connect_core.hpp"

#include "png_encode.hpp"
#include "qrcodegen.h"

#include <cmath>

bool connect_port_allowed(long port) {
  return port >= 1024 && port <= 65535 && port != 9020 && port != 9021 &&
         port != 9047 && port != 9048;
}

std::string connect_url(const std::string &address, int port) {
  return "http://" + address + ":" + std::to_string(port) + "/";
}

std::string connect_address(const std::string &host, const std::string &ip) {
  return host.empty() ? ip : host + ".local";
}

bool connect_hostname_valid(const std::string &name) {
  if (name.empty())
    return true;
  if (name.size() > 40 || name.front() == '-' || name.back() == '-')
    return false;
  for (char c : name) {
    if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-'))
      return false;
  }
  return true;
}

std::string connect_qr_name(const std::string &address, int port) {
  return "qr_" + address + "_" + std::to_string(port) + ".png";
}

namespace {

float round_box_distance(float x, float y, float half_size, float radius) {
  const float qx = std::fabs(x) - (half_size - radius);
  const float qy = std::fabs(y) - (half_size - radius);
  const float ox = qx > 0.0f ? qx : 0.0f;
  const float oy = qy > 0.0f ? qy : 0.0f;
  return std::sqrt(ox * ox + oy * oy) +
         std::fmin(std::fmax(qx, qy), 0.0f) - radius;
}

std::vector<uint8_t> draw_qr(const std::string &text, int module_px,
                             const QrLook &look, int *side) {
  constexpr int kMaxVersion = 10;
  if (side)
    *side = 0;
  if (text.empty() || module_px < 0 || module_px > 32)
    return {};
  const bool has_logo = look.logo_rgba && look.logo_side > 0;
  uint8_t qr[qrcodegen_BUFFER_LEN_FOR_VERSION(kMaxVersion)];
  uint8_t temp[qrcodegen_BUFFER_LEN_FOR_VERSION(kMaxVersion)];
  if (!qrcodegen_encodeText(text.c_str(), temp, qr,
                            has_logo ? qrcodegen_Ecc_HIGH
                                     : qrcodegen_Ecc_MEDIUM,
                            qrcodegen_VERSION_MIN, kMaxVersion,
                            qrcodegen_Mask_AUTO, !has_logo))
    return {};
  const int module_count = qrcodegen_getSize(qr);
  const int quiet_zone = look.quiet < 1 ? 1 : look.quiet;
  if (module_px == 0)
    module_px = look.max_side / (module_count + 2 * quiet_zone);
  if (module_px < 1)
    return {};
  const int size_px = (module_count + 2 * quiet_zone) * module_px;

  const float hole_radius = has_logo ? module_count * 0.13f : 0.0f;
  const float center = module_count * 0.5f;
  const auto finder_at = [&](int mx, int my, int *origin_x, int *origin_y) {
    const int fx = mx < 7 ? 0 : mx >= module_count - 7 ? module_count - 7 : -1;
    const int fy = my < 7 ? 0 : my >= module_count - 7 ? module_count - 7 : -1;
    if (fx < 0 || fy < 0 || (fx > 0 && fy > 0))
      return false;
    *origin_x = fx;
    *origin_y = fy;
    return true;
  };
  const auto in_hole = [&](int mx, int my) {
    const float dx = mx + 0.5f - center;
    const float dy = my + 0.5f - center;
    return hole_radius > 0.0f &&
           dx * dx + dy * dy <=
               (hole_radius + 0.5f) * (hole_radius + 0.5f);
  };
  const auto module_dark = [&](int mx, int my) {
    int origin_x = 0;
    int origin_y = 0;
    if (mx < 0 || my < 0 || mx >= module_count || my >= module_count ||
        finder_at(mx, my, &origin_x, &origin_y) || in_hole(mx, my))
      return false;
    return qrcodegen_getModule(qr, mx, my);
  };
  const auto dark_at = [&](float x, float y) {
    const int mx = static_cast<int>(std::floor(x));
    const int my = static_cast<int>(std::floor(y));
    int origin_x = 0;
    int origin_y = 0;
    if (mx >= 0 && my >= 0 && mx < module_count && my < module_count &&
        finder_at(mx, my, &origin_x, &origin_y)) {
      const float cx = x - (origin_x + 3.5f);
      const float cy = y - (origin_y + 3.5f);
      const bool ring =
          round_box_distance(cx, cy, 3.5f, 2.0f) <= 0.0f &&
          round_box_distance(cx, cy, 2.5f, 1.3f) > 0.0f;
      return ring || round_box_distance(cx, cy, 1.5f, 0.85f) <= 0.0f;
    }
    const float u = x - mx;
    const float v = y - my;
    const int sx = u < 0.5f ? -1 : 1;
    const int sy = v < 0.5f ? -1 : 1;
    const float du = u - 0.5f;
    const float dv = v - 0.5f;
    const bool round = du * du + dv * dv <= 0.25f;
    if (module_dark(mx, my))
      return round || module_dark(mx + sx, my) || module_dark(mx, my + sy);
    return !round && module_dark(mx + sx, my) &&
           module_dark(mx, my + sy) && module_dark(mx + sx, my + sy);
  };

  const auto channel = [](uint32_t color, int shift) {
    return static_cast<float>((color >> shift) & 0xff);
  };
  constexpr int kSamples = 4;
  std::vector<uint8_t> rgba(static_cast<size_t>(size_px) * size_px * 4, 0xff);
  for (int y = 0; y < size_px; ++y) {
    for (int x = 0; x < size_px; ++x) {
      int hits = 0;
      for (int j = 0; j < kSamples; ++j) {
        for (int i = 0; i < kSamples; ++i) {
          hits += dark_at(
              (x + (i + 0.5f) / kSamples) / module_px - quiet_zone,
              (y + (j + 0.5f) / kSamples) / module_px - quiet_zone);
        }
      }
      if (!hits)
        continue;
      const float coverage =
          static_cast<float>(hits) / (kSamples * kSamples);
      const float t = static_cast<float>(x + y) / (2.0f * size_px);
      uint8_t *pixel =
          &rgba[(static_cast<size_t>(y) * size_px + x) * 4];
      for (int c = 0; c < 3; ++c) {
        const int shift = 16 - 8 * c;
        const float from = channel(look.from, shift);
        const float to = channel(look.to, shift);
        const float ink = from + (to - from) * t;
        pixel[c] =
            static_cast<uint8_t>(255.0f + (ink - 255.0f) * coverage + 0.5f);
      }
    }
  }

  if (has_logo) {
    const int logo_size =
        static_cast<int>(hole_radius * 2.0f * module_px);
    const int offset = (size_px - logo_size) / 2;
    const int logo_side = look.logo_side;
    for (int y = 0; y < logo_size; ++y) {
      for (int x = 0; x < logo_size; ++x) {
        const float fx = (x + 0.5f) * logo_side / logo_size - 0.5f;
        const float fy = (y + 0.5f) * logo_side / logo_size - 0.5f;
        const int x0 = fx < 0 ? 0 : static_cast<int>(fx);
        const int y0 = fy < 0 ? 0 : static_cast<int>(fy);
        const int x1 = x0 + 1 < logo_side ? x0 + 1 : x0;
        const int y1 = y0 + 1 < logo_side ? y0 + 1 : y0;
        const float ax = fx - x0 < 0 ? 0.0f : fx - x0;
        const float ay = fy - y0 < 0 ? 0.0f : fy - y0;
        float out[4];
        for (int c = 0; c < 4; ++c) {
          const auto sample = [&](int sx, int sy) {
            return static_cast<float>(
                look.logo_rgba[(static_cast<size_t>(sy) * logo_side + sx) *
                                   4 +
                               c]);
          };
          out[c] =
              (sample(x0, y0) * (1.0f - ax) + sample(x1, y0) * ax) *
                  (1.0f - ay) +
              (sample(x0, y1) * (1.0f - ax) + sample(x1, y1) * ax) * ay;
        }
        const float alpha = out[3] / 255.0f;
        uint8_t *pixel =
            &rgba[(static_cast<size_t>(offset + y) * size_px + offset + x) *
                  4];
        for (int c = 0; c < 3; ++c) {
          pixel[c] = static_cast<uint8_t>(
              out[c] * alpha + pixel[c] * (1.0f - alpha) + 0.5f);
        }
      }
    }
  }

  if (look.corner > 0) {
    const float radius = static_cast<float>(look.corner);
    for (int y = 0; y < size_px; ++y) {
      for (int x = 0; x < size_px; ++x) {
        const float cx = x < radius ? radius
                         : x >= size_px - radius ? size_px - radius
                                                 : -1.0f;
        const float cy = y < radius ? radius
                         : y >= size_px - radius ? size_px - radius
                                                 : -1.0f;
        if (cx < 0.0f || cy < 0.0f)
          continue;
        int inside = 0;
        for (int j = 0; j < kSamples; ++j) {
          for (int i = 0; i < kSamples; ++i) {
            const float dx = x + (i + 0.5f) / kSamples - cx;
            const float dy = y + (j + 0.5f) / kSamples - cy;
            inside += dx * dx + dy * dy <= radius * radius;
          }
        }
        rgba[(static_cast<size_t>(y) * size_px + x) * 4 + 3] =
            static_cast<uint8_t>(255 * inside / (kSamples * kSamples));
      }
    }
  }

  std::vector<uint8_t> png = Png::Encode(size_px, size_px, rgba);
  if (side && !png.empty())
    *side = size_px;
  return png;
}

}

std::vector<uint8_t> connect_qr_png(const std::string &text, int module_px,
                                    int *side) {
  if (module_px < 1) {
    if (side)
      *side = 0;
    return {};
  }
  return draw_qr(text, module_px, QrLook{}, side);
}

std::vector<uint8_t> connect_qr_png(const std::string &text,
                                    const QrLook &look, int *side) {
  return draw_qr(text, 0, look, side);
}

uint32_t connect_qr_ink(uint32_t rgb) {
  float channels[3] = {((rgb >> 16) & 0xff) / 255.0f,
                       ((rgb >> 8) & 0xff) / 255.0f,
                       (rgb & 0xff) / 255.0f};
  const auto luminance = [&] {
    float value = 0.0f;
    const float weights[3] = {0.2126f, 0.7152f, 0.0722f};
    for (int i = 0; i < 3; ++i) {
      const float linear =
          channels[i] <= 0.04045f
              ? channels[i] / 12.92f
              : std::pow((channels[i] + 0.055f) / 1.055f, 2.4f);
      value += weights[i] * linear;
    }
    return value;
  };
  for (int i = 0; i < 40 && luminance() > 0.3f; ++i) {
    for (float &channel : channels)
      channel *= 0.92f;
  }
  return (static_cast<uint32_t>(std::lround(channels[0] * 255)) << 16) |
         (static_cast<uint32_t>(std::lround(channels[1] * 255)) << 8) |
         static_cast<uint32_t>(std::lround(channels[2] * 255));
}
