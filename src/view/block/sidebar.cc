#include "view/block/sidebar.h"

#include <memory>

#include "util/logger.h"
#include "view/block/sidebar_content/list_directory.h"
#include "view/block/sidebar_content/playlist_viewer.h"

namespace interface {

Sidebar::Sidebar(const std::shared_ptr<EventDispatcher>& dispatcher,
                 const std::string& optional_path,
                 const std::shared_ptr<util::FileHandler> file_handler,
                 const std::function<bool(const util::File& file)>& contains_audio_cb)
    : Block{dispatcher, model::BlockIdentifier::Sidebar,
            interface::Size{.width = kMaxColumns, .height = 0}} {
  // Initialize file handler
  file_handler_ = file_handler != nullptr ? file_handler : std::make_shared<util::FileHandler>();

  // Create all tabs
  tab_elem_[View::Files] = std::make_unique<ListDirectory>(
      GetId(), dispatcher, std::bind(&Sidebar::AskForFocus, this), keybinding::Sidebar::FocusList,
      file_handler_, kMaxColumns, optional_path, contains_audio_cb);

  tab_elem_[View::Playlist] = std::make_unique<PlaylistViewer>(
      GetId(), dispatcher, std::bind(&Sidebar::AskForFocus, this),
      keybinding::Sidebar::FocusPlaylist, file_handler_, kMaxColumns);

  // Set visualizer as active tab
  tab_elem_.SetActive(View::Files);
}

/* ********************************************************************************************** */

ftxui::Element Sidebar::OnRender() {
  ftxui::Decorator max_size = ftxui::size(ftxui::WIDTH, ftxui::EQUAL, kMaxColumns);
  ftxui::Elements buttons;

  auto block_focused = IsFocused();
  auto active_button = tab_elem_.active();

  // Append tab buttons
  for (const auto& [id, item] : tab_elem_.items()) {
    buttons.emplace_back(item->GetButton()->Render() | GetContentDecorator() |
                         (block_focused && id == active_button ? ftxui::bold : ftxui::nothing));
  }

  ftxui::Element title_border = ftxui::hbox(buttons);

  ftxui::Element view = tab_elem_.active_item()->Render() | max_size;

  return RenderWindow(title_border, view | ftxui::yflex);
}

/* ********************************************************************************************** */

bool Sidebar::OnEvent(ftxui::Event event) {
  if (event.is_mouse()) return OnMouseEvent(event);

  // Check if event is equal to a registered keybinding for any of the tab items
  if (auto found =
          std::find_if(tab_elem_.items().begin(), tab_elem_.items().end(),
                       [&event](const auto& t) { return t.second->GetKeybinding() == event; });
      found != tab_elem_.items().end()) {
    // Ask for focus if block is not focused
    if (!IsFocused()) {
      LOG("Asking for focus on Sidebar block");
      AskForFocus();
    }

    // Change tab item selected
    if (tab_elem_.active() != found->first) {
      LOG("Handle key to change tab item selected from ", *tab_elem_.active_item(), " to ",
          *found->second);
      tab_elem_.SetActive(found->first);
    }

    return true;
  }

  // If block is not focused, do not even try to handle event
  if (!IsFocused()) {
    return false;
  }

  // Otherwise, let item handle it
  return tab_elem_.active_item()->OnEvent(event);
}

/* ********************************************************************************************** */

bool Sidebar::OnCustomEvent(const CustomEvent& event) {
  // Process these events for all tab items, so the one not active also highlights the song playing
  // (or stops highlighting it), files tab can play next file even when it is not active, and
  // playlists tab saves URL replaced for a song
  if (event == CustomEvent::Identifier::UpdateSongInfo ||
      event == CustomEvent::Identifier::ClearSongInfo ||
      event == CustomEvent::Identifier::UpdateSongState ||
      event == CustomEvent::Identifier::ReplaceSongUrl) {
    for (const auto& [id, item] : tab_elem_.items()) item->OnCustomEvent(event);
    return false;
  }

  return tab_elem_.active_item()->OnCustomEvent(event);
}

/* ********************************************************************************************** */

void Sidebar::OnFocus() {
  // Update internal state for all buttons
  for (const auto& [id, item] : tab_elem_.items()) item->GetButton()->UpdateParentFocus(true);

  // Let files tab refresh its list (playlist tab is not notified, as it would reset its cursor)
  if (tab_elem_.active() == View::Files) {
    tab_elem_.active_item()->OnFocus();
  }
}

/* ********************************************************************************************** */

void Sidebar::OnLostFocus() {
  // Update internal state for all buttons
  for (const auto& [id, item] : tab_elem_.items()) item->GetButton()->UpdateParentFocus(false);
}

/* ********************************************************************************************** */

bool Sidebar::OnMouseEvent(ftxui::Event event) {
  for (const auto& [id, item] : tab_elem_.items()) {
    if (item->GetButton()->OnMouseEvent(event)) {
      tab_elem_.SetActive(id);
      return true;
    }
  }

  return tab_elem_.active_item()->OnMouseEvent(event);
}

}  // namespace interface
