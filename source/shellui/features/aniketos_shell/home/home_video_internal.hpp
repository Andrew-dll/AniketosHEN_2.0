#pragma once

#include "aniketos_ui/home_scene.hpp"
#include "aniketos_ui/mono_reflect.hpp"

#include <aniketos/distribution.h>

#include <initializer_list>
#include <string>
#include <vector>

namespace HomeVideo {

namespace HomeScene = AniketosUI::HomeScene;
namespace Reflect = AniketosUI::Reflect;

inline constexpr const char *kKillSwitch =
    ANIKETOS_DIST_USER_DATA_ROOT "/no_home_video";

extern int frame_count;
extern bool slow_tick;

bool start_server();
void set_served(const std::string &path);
int server_port();
int server_requests();

void scan_directory(const char *directory, std::vector<std::string> &found,
                    std::initializer_list<const char *> extensions);
void sort_by_file_name(std::vector<std::string> &files);

MonoMethod *overload_of(MonoClass *klass, const char *name, int parameters,
                        const char *type_text);
bool invoke(MonoObject *object, MonoMethod *method, void **arguments,
            MonoObject **result = nullptr);
bool call(MonoObject *object, const char *name, int parameters,
          void **arguments = nullptr, MonoObject **result = nullptr);
MonoObject *object_property(MonoObject *object, const char *getter);
MonoObject *make(MonoClass *klass);

struct ScreenSize {
  float width;
  float height;
};
MonoClass *ui3_class(const char *name);
ScreenSize size_of(MonoObject *root, ScreenSize preset = {1920.0f, 1080.0f});
bool prepare_layer(MonoObject *widget, ScreenSize size, const char *name,
                   const char *scale = nullptr);
void set_scale(MonoObject *widget, const char *member);
bool put_first(MonoObject *root, MonoObject *widget);
void remove_widget(MonoObject *widget);

MonoObject *stage();
void tick_stage();
bool stage_wanted();
void fade_to_black(bool black);
bool fade_black();
void reset_fade();
void tick_fade();

bool load_image(MonoObject *box, const char *path);
std::string shown_picture(bool video_shown);
void tick_image(bool video_shown);
MonoObject *picture_widget();

void tick_effects(MonoObject *base);
void raise_effects();

}
