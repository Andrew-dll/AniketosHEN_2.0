/* Adapted from Kabuki (https://github.com/stupiditytries/kabuki-ps5,
 * src/shellui/native-worker.inc), Copyright (C) stupiditytries,
 * GPL-3.0-or-later.
 */
#pragma once

#include "aniketos_ui/kit/kit.hpp"
#include "external_symbols.hpp"

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace AniketosUI::Kit {

class PuiBackend final : public Backend {
public:
  PuiBackend() = default;
  ~PuiBackend() override { Detach(); }
  PuiBackend(const PuiBackend &) = delete;
  PuiBackend &operator=(const PuiBackend &) = delete;

  bool Attach(MonoObject *parent, MonoObject *scene);
  void Detach();
  void Abandon();
  bool OwnsScene(const void *scene) const;

  Widget Panel(Widget parent, Box box, bool clip) override;
  Widget SkinBox(Widget parent, Box box, Skin kind, float radius) override;
  Widget Image(Widget parent, Box box, const std::string &uri) override;
  Widget Label(Widget parent, Box box, const TextStyle &style,
               const std::string &text) override;
  void Geometry(Widget w, Box box) override;
  void Show(Widget w, bool on) override;
  void Alpha(Widget w, float a) override;
  void Text(Widget w, const std::string &text) override;
  void Tint(Widget w, Rgb colour, float a) override;
  void Picture(Widget w, const std::string &uri) override;
  void Cover(Widget w) override;
  bool Focus(const FocusSpot &spot, int presses) override;
  void Play(Sound sound) override;
  bool Ok() const override { return ok_; }
  void Scale(Widget w, float s) override;
  void SetTrim(Widget w, int trim) override;

private:
  struct Node {
    uint32_t handle = 0;
    uint32_t asset = 0;
    MonoClass *klass = nullptr;
    std::string text, uri;
    float x = -9999, y = -9999, w = -1, h = -1, alpha = -1;
    float tint[4] = {-1, -1, -1, -1};
    int visible = -1;
    uint32_t transform = 0;
    float scale = -1;
    bool pivot_centre = false;
    Box base{};
  };
  struct Anchor {
    uint32_t handle = 0;
    float x = -1, y = -1, w = -1, h = -1, r = -1;
  };

  MonoObject *object(Widget w);
  Node *node(Widget w);
  Widget append(Widget parent, MonoClass *klass, Box box);
  bool set(Node &n, const char *setter, void *value, bool required = true);
  void release_asset(uint32_t &asset);
  uint32_t skin_asset(Skin kind, float w, float h, float radius);
  bool glass_attach();
  bool glass_place(const FocusSpot &spot, int presses);
  void glass_hide();
  void glass_detach();
  bool ring_place(const FocusSpot &spot);

  std::vector<Node> nodes_;
  std::unordered_map<uint64_t, uint32_t> skins_;
  std::vector<uint32_t> textures_;
  uint32_t scene_ = 0;
  float unit_ = 1, px_per_unit_ = 2;
  bool ok_ = false;

  uint32_t ui3_scene_ = 0, ui3_root_ = 0;
  Anchor anchors_[64];
  float ui3_unit_ = 1;
  int bound_ = -1, presses_ = -1;
  bool glass_tried_ = false, glass_ok_ = false, glass_shown_ = false;
  bool scaling_ = true;
  Widget ring_ = kNone;
};

}
