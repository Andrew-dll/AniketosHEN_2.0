uint32_t option_selection_key(const Option &option) {
  const bool has_id = option.id != OptionId::None;
  if (has_id && option.payload == 0 && option.external_key.empty())
    return 0x80000000u | static_cast<uint32_t>(option.id);

  uint32_t hash = 2166136261u;
  const auto add = [&hash](uint32_t value) {
    hash ^= value;
    hash *= 16777619u;
  };
  if (has_id)
    add(0x80000000u | static_cast<uint32_t>(option.id));
  add(static_cast<uint32_t>(option.type));
  add(static_cast<uint32_t>(option.target));
  add(static_cast<uint32_t>(option.title.size()));
  for (unsigned char character : option.title)
    add(character);
  add(static_cast<uint32_t>(option.payload));
  add(static_cast<uint32_t>(option.payload >> 32u));
  add(static_cast<uint32_t>(option.external_key.size()));
  for (unsigned char character : option.external_key)
    add(character);
  hash &= 0x7fffffffu;
  if (has_id)
    return 0x80000000u | (hash ? hash : 1u);
  return hash ? hash : 1u;
}

bool is_selectable(const Option &option) {
  return option.type != OptionType::Separator;
}

void clear_selection(PageState &state) {
  state.selected = 0;
  state.scroll = 0;
  state.selected_id = OptionId::None;
  state.selected_key = 0;
  state.selection_initialized = true;
}

void note_selection(PageState &state, const std::vector<Option> &options) {
  if (state.selected < state.scroll)
    state.scroll = state.selected;
  if (state.selected >= state.scroll + kMaxVisibleOptions)
    state.scroll = state.selected - kMaxVisibleOptions + 1;
  state.selected_id = options[state.selected].id;
  state.selected_key = option_selection_key(options[state.selected]);
  state.selection_initialized = true;
}

void ensure_selection(PageState &state, const std::vector<Option> &options) {
  const size_t count = options.size();
  if (count == 0 ||
      std::none_of(options.begin(), options.end(), is_selectable)) {
    clear_selection(state);
    return;
  }

  if (state.selection_initialized && state.selected_key != 0) {
    bool restored = false;
    size_t nearest = 0;
    size_t nearest_distance = 0;
    for (size_t i = 0; i < count; ++i) {
      if (option_selection_key(options[i]) != state.selected_key)
        continue;
      const size_t distance =
          i > state.selected ? i - state.selected : state.selected - i;
      if (!restored || distance < nearest_distance) {
        nearest = i;
        nearest_distance = distance;
        restored = true;
      }
    }
    if (restored) {
      state.selected = nearest;
    } else {
      state.selected = 0;
      state.scroll = 0;
    }
  }
  if (state.selected >= count)
    state.selected = count - 1;
  if (!is_selectable(options[state.selected])) {
    size_t next = state.selected;
    while (next < count && !is_selectable(options[next]))
      ++next;
    if (next < count) {
      state.selected = next;
    } else {
      size_t prev = std::min(state.selected, count - 1);
      while (prev > 0 && !is_selectable(options[prev]))
        --prev;
      state.selected = prev;
    }
  }
  note_selection(state, options);
}

void commit_selection(PageState &state, const std::vector<Option> &options,
                      size_t selected) {
  if (options.empty()) {
    clear_selection(state);
    return;
  }
  size_t at = std::min(selected, options.size() - 1);
  if (!is_selectable(options[at])) {
    size_t next = at;
    while (next < options.size() && !is_selectable(options[next]))
      ++next;
    if (next < options.size()) {
      at = next;
    } else {
      while (at > 0 && !is_selectable(options[at]))
        --at;
    }
  }
  state.selected = at;
  note_selection(state, options);
}
