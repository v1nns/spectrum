#include "view/element/internal/youtube_menu.h"

#include "view/element/util.h"

namespace interface::internal {

namespace {

//! Check if entry searches somewhere else (or mixes songs), which is an action instead of a result
bool IsAction(YoutubeMenu::Row::Kind kind) {
  using Kind = YoutubeMenu::Row::Kind;
  return kind == Kind::SearchChannels || kind == Kind::SearchPlaylists || kind == Kind::Mix;
}

}  // namespace

YoutubeMenu::YoutubeMenu(const std::shared_ptr<EventDispatcher>& dispatcher,
                         const TextAnimation::Callback& force_refresh, const Callback& on_click,
                         const StateCallback& get_state)
    : BaseMenu(dispatcher, force_refresh), on_click_{on_click}, get_state_{get_state} {}

/* ********************************************************************************************** */

void YoutubeMenu::UpdateStyleImpl() {
  const auto& theme = GetTheme();

  style_ = Style{
      .mark = ftxui::color(theme.dialog.menu_tag) | ftxui::bold,
      .missing = ftxui::color(theme.dialog.error) | ftxui::bold,
      .arrow = ftxui::color(theme.dialog.hint),
      .detail = ftxui::color(theme.dialog.menu_detail),
      .action = ftxui::color(theme.dialog.menu_action),
      .separator = ftxui::color(theme.dialog.pane_border),
      .entry = Colored(theme.dialog.menu_song),
  };
}

/* ********************************************************************************************** */

ftxui::Element YoutubeMenu::RenderImpl() {
  using Kind = Row::Kind;

  auto max_size =
      GetMaxColumns() ? ftxui::size(ftxui::WIDTH, ftxui::EQUAL, GetMaxColumns()) : ftxui::nothing;

  ftxui::Elements menu_entries;
  menu_entries.reserve(entries_.size());

  const int selected = *GetSelected();
  const int focused = *GetFocused();
  auto& boxes = GetBoxes();

  for (int i = 0; i < GetSize(); ++i) {
    const auto& entry = entries_.at(i);
    const RowState state = get_state_ ? get_state_(entry) : RowState{};

    bool is_focused = (focused == i);
    bool is_selected = (selected == i);

    const auto& type = style_.entry;
    ftxui::Decorator style = is_selected ? (is_focused ? type.selected_focused : type.selected)
                                         : (is_focused ? type.focused : type.normal);

    const bool action = IsAction(entry.kind);
    if ((action || entry.kind == Kind::More) && !is_selected && !is_focused) style = style_.action;

    // Group and release have an arrow telling whether they are expanded (except a release that is
    // never expanded), and what they contain is indented below them
    std::string lead(static_cast<std::size_t>(entry.depth * kIndentColumns), ' ');
    const bool arrow = entry.kind == Kind::Group || (entry.kind == Kind::Release && !entry.leaf);

    if (arrow) {
      lead += state.expanded ? "▾ " : "▸ ";
    } else if (entry.kind == Kind::Release || entry.kind == Kind::Track ||
               entry.kind == Kind::More) {
      lead += std::string(kArrowColumns, ' ');
    }

    std::string mark;
    if (state.mark.has_value()) {
      switch (*state.mark) {
        case Mark::None:
          mark = "[ ] ";
          break;
        case Mark::Some:
          mark = "[~] ";
          break;
        case Mark::All:
          mark = "[x] ";
          break;
        case Mark::Missing:
          mark = "[!] ";
          break;
      }
    }

    const std::string detail = state.detail.value_or(entry.detail);

    // Actions are set apart from the results listed above them
    if (action && i > 0 && !IsAction(entries_.at(i - 1).kind)) {
      menu_entries.push_back(ftxui::separatorLight() | style_.separator);
    }

    menu_entries.push_back(
        ftxui::hbox({
            RenderPrefix(is_selected),
            ftxui::text(lead) | style_.arrow,
            ftxui::text(mark) | (state.mark == Mark::Missing ? style_.missing : style_.mark),
            ellipsized_text(entry.text, 1) | style |
                (entry.kind == Kind::Group ? ftxui::bold : ftxui::nothing) | ftxui::xflex,
            ftxui::text(detail.empty() ? "" : " " + detail) | style_.detail,
        }) |
        max_size | (is_focused ? ftxui::select : ftxui::nothing) | ftxui::reflect(boxes[i]));
  }

  // Box is the whole space for entries (even when empty), so mouse wheel works anywhere on it
  return ftxui::vbox(menu_entries) | ftxui::yframe | ftxui::flex | ftxui::reflect(Box());
}

/* ********************************************************************************************** */

bool YoutubeMenu::OnClickImpl() {
  auto active = GetActiveEntryImpl();
  if (!active.has_value()) return false;

  return on_click_(*active);
}

/* ********************************************************************************************** */

std::optional<YoutubeMenu::Row> YoutubeMenu::GetActiveEntryImpl() const {
  const int index = GetSelected();

  if (index < 0 || index >= GetSizeImpl()) return std::nullopt;
  return entries_.at(index);
}

}  // namespace interface::internal
