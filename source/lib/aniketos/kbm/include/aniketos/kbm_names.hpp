#pragma once

#include <aniketos/kbm_profile.hpp>

#include <string>

namespace aniketos::kbm {

std::string InputName(Input input);
bool ParseInput(const char *name, Input *out);
std::string InputDisplayName(Input input);

std::string ButtonsName(uint32_t mask);
bool ParseButtons(const char *names, uint32_t *out);

std::string OutputName(const OutputDef &output);
bool ParseOutput(const char *name, OutputDef *out);

const char *GestureName(Gesture g);
bool ParseGesture(const char *name, Gesture *out);
const char *ModeName(Mode m);
bool ParseMode(const char *name, Mode *out);
const char *MouseModeName(MouseMode m);
bool ParseMouseMode(const char *name, MouseMode *out);
const char *DeadzoneShapeName(DeadzoneShape s);
bool ParseDeadzoneShape(const char *name, DeadzoneShape *out);
const char *OpposingName(Opposing o);
bool ParseOpposing(const char *name, Opposing *out);

}
