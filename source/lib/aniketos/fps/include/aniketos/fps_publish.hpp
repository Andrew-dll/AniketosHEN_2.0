/* Copyright (C) 2026 OnionHEN / LightningMods */
#pragma once

#include <aniketos/fps_sample.h>

namespace aniketos {
namespace fps {

bool publish_open();
void publish_close();
void publish(const AniketosFpsSample &sample);

}
}
