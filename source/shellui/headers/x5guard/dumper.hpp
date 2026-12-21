#pragma once

#include "x5guard/dumper_format.hpp"

#include <cstddef>
#include <string>

namespace X5Guard::Dumper {

const char *Folder();
int SavedCount();
void OnDecrypted(const unsigned char *data, size_t size);
void SetLoadingApp(const std::string *app);
void ForgetSaved();
bool FolderUsage(unsigned long long *bytes, int *files);
bool DeleteAll();
void ShowPendingBanner();

}
