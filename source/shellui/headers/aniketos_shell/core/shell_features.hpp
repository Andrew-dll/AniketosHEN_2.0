#pragma once

struct MonoImage;

namespace ShellFeatures {

void Install(MonoImage *react_pui, MonoImage *pui);
void StartWorkers();
void BeforeNativeFrame();

struct AfterNativeFrame {
  ~AfterNativeFrame();
};

}
