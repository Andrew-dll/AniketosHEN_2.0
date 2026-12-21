#include "aniketos_shell/home/home_rows.hpp"

#include "aniketos_shell/home/hidden_apps.hpp"
#include "aniketos_shell/home/home_tabs_store.hpp"
#include "aniketos_ui/mono_reflect.hpp"
#include "hooked_funcs.hpp"
#include "x5guard/diag.hpp"

#include <aniketos/detour.h>
#include <cctype>
#include <string>

namespace HomeRows {
namespace {

using AniketosUI::Reflect::FieldValue;
using HomeTabsStore::StockRow;

using BuildWhere = MonoString *(*)(MonoObject *, MonoObject *);
BuildWhere s_build_where_original = nullptr;

std::string upper(std::string text) {
  for (char &c : text)
    c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
  return text;
}

std::string enum_name(MonoObject *boxed) {
  MonoObject *exception = nullptr;
  MonoString *shown = boxed ? mono_object_to_string(boxed, &exception) : nullptr;
  return exception ? std::string() : Mono_to_String(shown);
}

size_t trailing_clause(const std::string &upper_where, size_t from) {
  size_t at = std::string::npos;
  for (const char *bound : {"ORDER BY", "GROUP BY", "LIMIT"}) {
    const size_t found = upper_where.find(bound, from);
    if (found != std::string::npos && (at == std::string::npos || found < at))
      at = found;
  }
  return at;
}

std::string with_added(const std::string &where, const std::string &ids) {
  if (ids.empty())
    return where;
  const std::string upper_where = upper(where);
  const size_t at = upper_where.find("WHERE");
  if (at == std::string::npos)
    return where;
  const size_t end = trailing_clause(upper_where, at + 5);
  const size_t tail = end == std::string::npos ? where.size() : end;
  const std::string original = where.substr(at + 5, tail - at - 5);
  return where.substr(0, at) + "WHERE ((" + original +
         ") OR (icon.visible = 1 AND icon.titleId IN (" + ids + ") ) ) " +
         where.substr(tail);
}

std::string append_condition(const std::string &where,
                             const std::string &clause) {
  const std::string upper_where = upper(where);
  if (upper_where.find("WHERE") == std::string::npos)
    return where;
  size_t at = std::string::npos;
  for (const char *bound : {"ORDER BY", "GROUP BY", "LIMIT"}) {
    const size_t found = upper_where.find(bound);
    if (found != std::string::npos && (at == std::string::npos || found < at))
      at = found;
  }
  if (at == std::string::npos)
    return where + clause;
  return where.substr(0, at) + clause + where.substr(at);
}

std::string without(const std::string &where, const std::string &ids) {
  return ids.empty() ? where
                     : append_condition(where, " AND (icon.titleId NOT IN (" +
                                                    ids + ") ) ");
}

std::string only_titles(const std::string &where, const std::string &ids) {
  const std::string in = "(" + (ids.empty() ? std::string("''") : ids) + ")";
  const std::string upper_where = upper(where);
  const size_t tail = trailing_clause(upper_where, 0);
  const std::string suffix =
      tail == std::string::npos ? std::string() : where.substr(tail);
  if (where.find('?') == std::string::npos)
    return " WHERE (icon.visible = 1 )  AND (icon.titleId IN " + in + " ) " +
           suffix;
  const std::string clause = " AND (icon.titleId IN " + in + " ) ";
  if (tail == std::string::npos)
    return where + clause;
  return where.substr(0, tail) + clause + suffix;
}

MonoString *changed_string(MonoString *where, const std::string &original,
                           const std::string &changed) {
  return changed == original
             ? where
             : mono_string_new(mono_domain_get(), changed.c_str());
}

MonoString *rewrite(MonoObject *accessor, MonoString *where) {
  if (!where || !accessor)
    return where;
  MonoObject *limit = FieldValue(accessor, "contentLimit");
  const int32_t content_limit =
      limit ? *static_cast<int32_t *>(mono_object_unbox(limit)) : 0;
  if (content_limit >= HomeTabsStore::kContentLimitFirst &&
      content_limit <= HomeTabsStore::kContentLimitLast) {
    const std::string original = Mono_to_String(where);
    const std::string changed =
        without(only_titles(original, HomeTabsStore::TitlesSql(content_limit)),
                HiddenApps::SqlList());
    return changed_string(where, original, changed);
  }
  const std::string space =
      enum_name(FieldValue(accessor, "filterTypeDispLocationSpace"));
  if (space != "Game" && space != "Media")
    return where;
  const std::string switcher =
      enum_name(FieldValue(accessor, "filterTypeDispLocationExperienceSwitcher"));
  if (switcher != "Display")
    return where;
  const std::string original = Mono_to_String(where);
  if (space == "Media") {
    const std::string changed = without(
        without(with_added(original,
                           HomeTabsStore::AddedSql(StockRow::Media)),
                HomeTabsStore::HiddenSql(StockRow::Media)),
        HiddenApps::SqlList());
    return changed_string(where, original, changed);
  }
  const std::string changed = without(
      without(with_added(original, HomeTabsStore::AddedSql(StockRow::Games)),
              HomeTabsStore::HiddenSql(StockRow::Games)),
      HiddenApps::SqlList());
  return changed_string(where, original, changed);
}

MonoString *build_where_hook(MonoObject *accessor, MonoObject *binds) {
  return rewrite(accessor, s_build_where_original(accessor, binds));
}

using BuildWhere0 = MonoString *(*)(MonoObject *);
BuildWhere0 s_build_where0_original = nullptr;

MonoString *build_where0_hook(MonoObject *accessor) {
  return rewrite(accessor, s_build_where0_original(accessor));
}

}

void Install() {
  X5Guard::Diag::Scope scope("HomeRows");
  if (s_build_where_original || s_build_where0_original)
    return;
  MonoImage *db = getDLLimage("Sce.Vsh.Accessor.Db.dll");
  if (!db) {
    X5Guard::Diag::FeatureOff("HomeRows", "Sce.Vsh.Accessor.Db.dll not loaded");
    return;
  }
  MonoClass *accessor =
      mono_class_from_name(db, "Sce.Vsh.Accessor.Db", "AppBrowseItemAccessor");
  X5Guard::Diag::Note(X5Guard::Diag::Kind::Class,
                      "Sce.Vsh.Accessor.Db.AppBrowseItemAccessor",
                      accessor != nullptr);
  uint64_t address = 0;
  {
    X5Guard::Diag::Probe probe;
    address =
        accessor ? Get_Address_of_Method(db, accessor, "BuildWhereClause", 1) : 0;
  }
  bool hooked =
      address &&
      InstallDetour(address, reinterpret_cast<void *>(&build_where_hook),
                    reinterpret_cast<void **>(&s_build_where_original));
  if (!address && accessor) {
    MonoMethod *older =
        AniketosUI::Reflect::DeclaredMethod(accessor, "BuildWhereClause", 0);
    if (older &&
        !AniketosUI::Reflect::HasSignature(older, {}, "System.String")) {
      X5Guard::Diag::Note(X5Guard::Diag::Kind::Method,
                          "Sce.Vsh.Accessor.Db.AppBrowseItemAccessor."
                          "BuildWhereClause/0",
                          false, "does not return System.String");
    } else {
      address = Get_Address_of_Method(db, accessor, "BuildWhereClause", 0);
      hooked =
          address &&
          InstallDetour(address, reinterpret_cast<void *>(&build_where0_hook),
                        reinterpret_cast<void **>(&s_build_where0_original));
    }
  }
  if (!hooked) {
    s_build_where_original = nullptr;
    s_build_where0_original = nullptr;
    X5Guard::Diag::FeatureOff("HomeRows",
                              address ? "AppBrowseItemAccessor.BuildWhereClause "
                                        "not hooked"
                                      : "AppBrowseItemAccessor.BuildWhereClause/1 "
                                        "and /0 not found");
  }
}

bool Ready() {
  return s_build_where_original != nullptr ||
         s_build_where0_original != nullptr;
}

}
