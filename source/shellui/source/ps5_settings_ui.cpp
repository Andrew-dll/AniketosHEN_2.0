/* Copyright (C) 2025 OnionHEN / LightningMods */

#include "ps5_settings_ui.hpp"

#include <sstream>

namespace ps5ui {
namespace {

const char *style_attr(Style style) {
  switch (style) {
  case Style::Center:
    return "center";
  case Style::Left:
    return "left";
  case Style::None:
    break;
  }
  return nullptr;
}

const char *kind_tag(Node::Kind kind) {
  switch (kind) {
  case Node::Kind::SettingList:
    return "setting_list";
  case Node::Kind::Toggle:
    return "toggle_switch";
  case Node::Kind::Button:
    return "button";
  case Node::Kind::Label:
    return "label";
  case Node::Kind::Link:
    return "link";
  case Node::Kind::List:
    return "list";
  case Node::Kind::ListItem:
    return "list_item";
  case Node::Kind::TextField:
    return "text_field";
  case Node::Kind::UserCustom:
    return "user_custom";
  case Node::Kind::Option:
    return "option";
  case Node::Kind::OptionItem:
    return "option_item";
  }
  return "unknown";
}

bool is_container(Node::Kind kind) {
  return kind == Node::Kind::SettingList || kind == Node::Kind::List ||
         kind == Node::Kind::Option;
}

std::string escape_text(std::string_view text, bool escape_slashes) {
  std::string out;
  out.reserve(text.size() + 8);
  for (char c : text) {
    switch (c) {
    case '&':
      out += "&amp;";
      break;
    case '<':
      out += "&lt;";
      break;
    case '>':
      out += "&gt;";
      break;
    case '"':
      out += "&quot;";
      break;
    case '/':
      if (escape_slashes)
        out += "//";
      else
        out += c;
      break;
    default:
      out += c;
      break;
    }
  }
  return out;
}

void write_attr(std::ostringstream &out, const char *key, std::string_view value) {
  out << ' ' << key << "=\"" << escape_xml(value) << '"';
}

void write_open_tag(std::ostringstream &out, const Node &node, bool self_close) {
  out << '<' << kind_tag(node.kind);
  for (const auto &[key, value] : node_attributes(node))
    write_attr(out, key.c_str(), value);
  out << (self_close ? "/>\n" : ">\n");
}

void serialize_node(std::ostringstream &out, const Node &node) {
  if (is_container(node.kind)) {
    write_open_tag(out, node, false);
    for (const Node &child : node.children)
      serialize_node(out, child);
    out << "</" << kind_tag(node.kind) << ">\n";
  } else {
    write_open_tag(out, node, true);
  }
}

}

const char *node_tag(Node::Kind kind) { return kind_tag(kind); }

std::vector<std::pair<std::string, std::string>> node_attributes(const Node &node) {
  std::vector<std::pair<std::string, std::string>> result;
  const auto &attrs = node.attrs;
  result.emplace_back("id", attrs.id);
  if (node.kind != Node::Kind::UserCustom && !attrs.title.empty())
    result.emplace_back("title", attrs.title);
  const auto add_optional = [&](const char *key, const auto &value) {
    if (value)
      result.emplace_back(key, *value);
  };
  add_optional("second_title", attrs.second_title);
  add_optional("description", attrs.description);
  if (attrs.icon) {
    std::string path;
    for (char c : *attrs.icon) {
      path += c;
      if (c == '/')
        path += '/';
    }
    result.emplace_back("icon", std::move(path));
  }
  add_optional("file", attrs.file);
  add_optional("key", attrs.key);
  add_optional("keyboard_type", attrs.keyboard_type);
  add_optional("min_length", attrs.min_length);
  add_optional("max_length", attrs.max_length);
  add_optional("value", attrs.value);
  add_optional("confirm", attrs.confirm);
  add_optional("confirm_phrase", attrs.confirm_phrase);
  add_optional("initial_focus_to", attrs.initial_focus_to);
  add_optional("list_size", attrs.list_size);
  add_optional("list_highlight", attrs.list_highlight);
  add_optional("raw_title", attrs.raw_title);
  add_optional("height", attrs.height);
  if (attrs.restorable)
    result.emplace_back("restorable", *attrs.restorable ? "true" : "false");
  if (const char *style = style_attr(attrs.style))
    result.emplace_back("style", style);
  return result;
}

std::string escape_xml(std::string_view text) {
  return escape_text(text, false);
}

std::string escape(std::string_view text) {
  return escape_text(text, true);
}

ListBuilder &ListBuilder::item(std::string id, std::string title,
                               std::string value,
                               std::optional<std::string> icon) {
  Node node;
  node.kind = Node::Kind::ListItem;
  node.attrs.id = std::move(id);
  node.attrs.title = std::move(title);
  node.attrs.value = std::move(value);
  node.attrs.icon = std::move(icon);
  list_node_.children.push_back(std::move(node));
  return *this;
}

Page::Page(std::string root_list_id, std::string root_title, std::string plugin)
    : plugin_(std::move(plugin)) {
  root_.kind = Node::Kind::SettingList;
  root_.attrs.id = std::move(root_list_id);
  root_.attrs.title = std::move(root_title);
  bind(&root_);
}

Page &Page::root_style(Style style) {
  root_.attrs.style = style;
  return *this;
}

Page &Page::root_focus(std::string id) {
  root_.attrs.initial_focus_to = std::move(id);
  return *this;
}

Page &Page::root_icon(std::string icon) {
  root_.attrs.icon = std::move(icon);
  return *this;
}

Page &Page::root_list_size(std::string size) {
  root_.attrs.list_size = std::move(size);
  return *this;
}

Page &Page::root_restorable(bool restorable) {
  root_.attrs.restorable = restorable;
  return *this;
}

std::string Page::build() const {
  return build_document(root_, plugin_);
}

std::string build_document(const Node &root, std::string_view plugin) {
  std::ostringstream out;
  out << "<?xml version=\"1.0\" encoding=\"UTF-8\" ?>\n"
      << "<system_settings version=\"1.0\" plugin=\"" << escape_xml(plugin)
      << "\">\n";
  serialize_node(out, root);
  out << "</system_settings>\n";
  return out.str();
}

}
