#pragma once

struct GamePadData;
struct MonoImage;
struct MonoObject;

namespace AniketosShell {

bool Initialize(MonoImage *app_system, MonoImage *pui);
void Tick();
bool ShouldSuppressShellInput();
bool FilterPad(GamePadData &data);
MonoObject *HostRoot();

}
