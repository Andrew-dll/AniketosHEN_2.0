#pragma once

#include "monodef.h"

#include <string>

namespace AniketosUI::HomeScene {

MonoObject *Root();
MonoObject *OwnRoot();
bool Contains(MonoObject *widget);

void VisitSceneRoots(void (*visit)(MonoObject *root, void *context),
                     void *context);

void ResolveDisposedGetter(MonoClass *widget_class);
bool IsDisposed(MonoObject *widget);

MonoObject *Parent(MonoObject *widget);
MonoObject *TopWidget(MonoObject *widget);

MonoObject *PropertyObject(MonoObject *object, const char *name);
std::string PropertyText(MonoObject *object, const char *name);

void RemoveStaleChildren(MonoObject *root);

}
