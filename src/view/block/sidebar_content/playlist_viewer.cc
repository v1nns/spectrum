#include "view/block/sidebar_content/playlist_viewer.h"

#include <algorithm>
#include <functional>
#include <iomanip>
#include <string>

#include "ftxui/dom/elements.hpp"
#include "model/question_data.h"
#include "util/logger.h"
#include "view/base/keybinding.h"
#include "view/element/style.h"

namespace interface {

Button::Style PlaylistViewer::kButtonStyle = Button::Style{
    .colors = [] { return GetTheme().sidebar.button; },
};

/* ********************************************************************************************** */

PlaylistViewer::PlaylistViewer(const model::BlockIdentifier& id,
                               const std::shared_ptr<EventDispatcher>& dispatcher,
                               const FocusCallback& on_focus, const keybinding::Key& keybinding,
                               const std::shared_ptr<util::FileHandler>& file_handler,
                               int max_columns)
    : TabItem(id, dispatcher, on_focus, keybinding, std::string{kTabName}),
      max_columns_(max_columns),
      file_handler_(file_handler),
      menu_(menu::CreatePlaylistMenu(
          dispatcher,

          // Callback to force a UI refresh
          [this] {
            auto dispatcher = dispatcher_.lock();
            if (!dispatcher) return;

            dispatcher->SendEvent(interface::CustomEvent::Refresh());
          },

          // Callback triggered on menu item click
          [this](const auto& active) {
            if (!active || active->songs.empty()) return false;

            auto dispatcher = dispatcher_.lock();
            if (!dispatcher) return false;

            LOG("Handle on_click event on playlist menu entry=", std::quoted(active->name));
            auto event_selection = interface::CustomEvent::NotifyPlaylistSelection(*active);
            dispatcher->SendEvent(event_selection);

            return true;
          })) {
  // Set max columns for an entry in menu
  menu_->SetMaxColumns(max_columns);

  // Initialize playlist buttons
  CreateButtons();

  // Attempt to parse playlists file
  if (model::Playlists parsed; file_handler_->ParsePlaylists(parsed) && !parsed.empty()) {
    menu_->SetEntries(parsed);

    // Enable them again
    btn_modify_->Enable();
    btn_delete_->Enable();
  }
}

/* ********************************************************************************************** */

ftxui::Element PlaylistViewer::Render() {
  static constexpr int kNumberOfElements = 2;

  ftxui::Elements entries;
  entries.reserve(kNumberOfElements);

  entries.push_back(menu_->Render() | ftxui::yflex_grow);

  // Append all buttons at the bottom of the block, as hints for their keybindings
  auto separator = [] {
    return ftxui::text(std::string{kSeparator}) |
           ftxui::color(GetTheme().sidebar.button.disabled.foreground);
  };

  entries.push_back(ftxui::hbox({
      ftxui::filler(),
      btn_create_->Render(),
      separator(),
      btn_modify_->Render(),
      separator(),
      btn_delete_->Render(),
      ftxui::filler(),
  }));

  return ftxui::vbox(entries) | ftxui::reflect(box_) | ftxui::flex;
}

/* ********************************************************************************************** */

bool PlaylistViewer::OnEvent(const ftxui::Event& event) {
  if (menu_->OnEvent(event)) return true;

  if (event == keybinding::Playlist::Create) {
    LOG("Handle key to invoke playlist dialog for create");
    btn_create_->OnClick();
    return true;
  }

  if (event == keybinding::Playlist::Modify && btn_modify_->IsActive()) {
    LOG("Handle key to invoke playlist dialog for modify");
    btn_modify_->OnClick();
    return true;
  }

  if (event == keybinding::Playlist::Delete && btn_delete_->IsActive()) {
    LOG("Handle key to invoke question dialog for delete");
    btn_delete_->OnClick();
    return true;
  }

  return false;
}

/* ********************************************************************************************** */

bool PlaylistViewer::OnMouseEvent(ftxui::Event& event) {
  if (menu_->OnMouseEvent(event)) {
    // Set focus on parent block, so keys go to this list after clicking on it
    if (on_focus_) on_focus_();

    return true;
  }

  if (btn_create_->OnMouseEvent(event)) return true;
  if (btn_delete_->OnMouseEvent(event)) return true;
  if (btn_modify_->OnMouseEvent(event)) return true;

  return false;
}

/* ********************************************************************************************** */

bool PlaylistViewer::OnCustomEvent(const CustomEvent& event) {
  if (event == CustomEvent::Identifier::UpdateSongInfo) {
    LOG("Received new playlist's song information from player");

    // Set current song
    auto current_song = event.GetContent<model::Song>();
    bool found = menu_->SetEntryHighlighted(current_song);

    if (found) {
      // Get updated list and save to file
      model::Playlists playlists = menu_->actual().GetEntries();
      bool result = file_handler_->SavePlaylists(playlists);
    }
  }

  if (event == CustomEvent::Identifier::ClearSongInfo) {
    LOG("Clear current song information");
    menu_->ResetHighlight();
  }

  // Song is played from another URL, as its video is not available anymore
  if (event == CustomEvent::Identifier::ReplaceSongUrl) {
    auto replacement = event.GetContent<model::UrlReplacement>();

    if (menu_->actual().ReplaceSongUrl(replacement)) {
      bool result = file_handler_->SavePlaylists(menu_->actual().GetEntries());
      LOG("Replaced song URL=", replacement, " in playlists, saved=", result);
    }
  }

  // Receive modified playlist from dialog
  if (event == CustomEvent::Identifier::SavePlaylistsToFile) {
    LOG("Save playlists to JSON");

    // Update UI state
    auto modified_playlist = event.GetContent<model::Playlist>();
    menu_->UpdateOrEmplace(modified_playlist);

    // Make sure to enable them
    btn_modify_->Enable();
    btn_delete_->Enable();

    // Get updated list and save to file
    model::Playlists playlists = menu_->actual().GetEntries();
    bool result = file_handler_->SavePlaylists(playlists);

    LOG("Operation to save playlists in a JSON file, result=", result ? "success" : "error");
    return true;
  }

  return false;
}

/* ********************************************************************************************** */

void PlaylistViewer::OnFocus() {
  // TODO: evaluate this parse right here...
  // Attempt to parse playlists file
  if (model::Playlists parsed; file_handler_->ParsePlaylists(parsed) && !parsed.empty()) {
    menu_->SetEntries(parsed);

    // Enable them again
    btn_modify_->Enable();
    btn_delete_->Enable();
  } else {
    // Make sure to disable them
    btn_modify_->Disable();
    btn_delete_->Disable();
  }
}

/* ********************************************************************************************** */

std::vector<std::string> PlaylistViewer::GetPlaylistNames(std::optional<int> skip_index) const {
  std::vector<std::string> names;

  for (const auto& playlist : menu_->actual().GetEntries()) {
    if (skip_index.has_value() && playlist.index == *skip_index) continue;
    names.push_back(playlist.name);
  }

  return names;
}

/* ********************************************************************************************** */

void PlaylistViewer::CreateButtons() {
  btn_create_ = Button::make_button_hint(
      "c", "create",
      [this]() {
        auto disp = dispatcher_.lock();
        if (!disp) return false;

        LOG("Handle callback for Create button");

        // Set this block as active (focused)
        on_focus_();

        // Index is chosen here, so the dialog can save the new playlist more than once
        int next_index = 0;
        for (const auto& playlist : menu_->actual().GetEntries()) {
          next_index = std::max(next_index, playlist.index + 1);
        }

        model::PlaylistOperation operation{
            .action = model::PlaylistOperation::Operation::Create,
            .playlist = model::Playlist{.index = next_index},
            .other_names = GetPlaylistNames(),
        };

        auto event = interface::CustomEvent::ShowPlaylistManager(operation);
        disp->SendEvent(event);

        return true;
      },
      kButtonStyle);

  btn_modify_ = Button::make_button_hint(
      "o", "modify",
      [this]() {
        auto dispatcher = dispatcher_.lock();
        const auto& entry = menu_->GetActiveEntry();

        if (!dispatcher || !entry) return false;

        LOG("Handle callback for Modify button, entry=", *entry);

        // Set this block as active (focused)
        on_focus_();

        model::PlaylistOperation operation{
            .action = model::PlaylistOperation::Operation::Modify,
            .playlist = *entry,
            .other_names = GetPlaylistNames(entry->index),
        };

        auto event = interface::CustomEvent::ShowPlaylistManager(operation);
        dispatcher->SendEvent(event);

        return true;
      },
      kButtonStyle);

  btn_delete_ = Button::make_button_hint(
      "d", "delete",
      [this]() {
        auto dispatcher = dispatcher_.lock();
        const auto& entry = menu_->GetActiveEntry();

        if (!dispatcher || !entry) return false;

        LOG("Handle callback for Delete button, entry=", *entry);

        // Set this block as active (focused)
        on_focus_();

        model::QuestionData content{
            .question = std::string("Do you want to delete \"" + entry->name + "\"?"),
            .cb_yes = std::bind(&PlaylistViewer::OnYes, this),
        };

        auto event_dialog = interface::CustomEvent::ShowQuestionDialog(content);
        dispatcher->SendEvent(event_dialog);

        return true;
      },
      kButtonStyle);

  // Start with them disabled, until we parse some playlist from cache file
  btn_modify_->Disable();
  btn_delete_->Disable();
}

/* ********************************************************************************************** */

void PlaylistViewer::OnYes() {
  // Receive delete operation from question dialog
  const auto& entry = menu_->GetActiveEntry();
  if (!entry) return;

  LOG("Deleting playlist=", *entry);
  menu_->Erase(*entry);
  model::Playlists playlists = menu_->actual().GetEntries();

  bool result = file_handler_->SavePlaylists(playlists);
  LOG("Operation to save playlists in JSON file, result=", result ? "success" : "error");

  if (playlists.empty()) {
    // Make sure to disable them
    btn_modify_->Disable();
    btn_delete_->Disable();
  }
}

}  // namespace interface
