#include "connect/server_internal.hpp"

#define CONNECT_SITE_FILE(name, sym)                                           \
  extern "C" const unsigned char sym##_start[];                                \
  extern "C" const uint64_t sym##_size;
#include "connect_site_files.inc"
#undef CONNECT_SITE_FILE

namespace web {

const SiteFile kSiteFiles[] = {
#define CONNECT_SITE_FILE(name, sym) {name, sym##_start, &sym##_size},
#include "connect_site_files.inc"
#undef CONNECT_SITE_FILE
    {nullptr, nullptr, nullptr}};

}
