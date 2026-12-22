#include "view/element/playlist_dialog.h"

#include <algorithm>
#include <filesystem>
#include <iomanip>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "ftxui/component/component.hpp"
#include "ftxui/dom/elements.hpp"
#include "ftxui/screen/string.hpp"
#include "model/playlist_operation.h"
#include "util/formatter.h"
#include "util/url.h"
#include "view/element/style.h"
#include "view/element/util.h"

namespace interface {

namespace {

//! Remove spaces from both ends of the given text
std::string Trim(const std::string& text) {
  static constexpr std::string_view kSpaces = " \t";

  auto first = text.find_first_not_of(kSpaces);
  if (first == std::string::npos) return "";

  return text.substr(first, text.find_last_not_of(kSpaces) - first + 1);
}

}  // namespace

/* ********************************************************************************************** */

PlaylistDialog::PlaylistDialog(const std::shared_ptr<EventDispatcher>& dispatcher,
                               const std::function<bool(const util::File& file)>& contains_audio_cb,
                               const std::string& optional_path,
                               const std::function<bool()>& stream_available_cb,
                               const PlaylistFetchCallback& fetch_playlist_cb,
                               const ArtistBrowser::FetchCallbacks& search_cbs)
    : Dialog(dispatcher,
             Size{.width = 0.6f, .height = 0.8f, .min_column = kMinColumns, .min_line = kMinLines},
             Style{.background = &Theme::Dialog::background,
                   .foreground = &Theme::Dialog::foreground,
                   .close_button = true}),
      base_path_(),
      stream_available_cb_(stream_available_cb),
      fetch_playlist_cb_(fetch_playlist_cb),
      search_cbs_(search_cbs),
      import_{[this] {
                // Spinner is animated while importing, and result is applied once it finishes
                if (auto dispatcher = GetDispatcher(); dispatcher) {
                  dispatcher->SendEvent(interface::CustomEvent::Refresh());
                }
              },
              "import"},
      menu_files_(menu::CreateFileMenu(
          dispatcher, std::make_shared<util::FileHandler>(),

          // Callback to force a UI refresh
          [this] {
            auto dispatcher = GetDispatcher();
            if (!dispatcher) return;

            dispatcher->SendEvent(interface::CustomEvent::Refresh());
          },

          // Callback triggered on menu item click
          [this, contains_audio_cb](const std::optional<util::File>& active) {
            if (!active) return false;

            // Send user action to controller, try to play selected entry
            auto dispatcher = GetDispatcher();
            if (!dispatcher) return false;

            LOG("Handle on_click event on menu entry=", *active);

            if (contains_audio_cb(*active)) {
              LOG("Adding new song=", std::quoted(active->filename().string()),
                  " to modified playlist=", std::quoted(modified_playlist_->name));
              model::Song new_song{.index = modified_playlist_->songs.size(), .filepath = *active};

              modified_playlist_->songs.emplace_back(new_song);
              menu_playlist_->Emplace(new_song);

              UpdateButtonState();
            }

            return true;
          },
          menu::Style::Alternative, optional_path)),

      menu_playlist_(menu::CreateSongMenu(
          dispatcher,

          // Callback to force a UI refresh
          [this] {
            auto dispatcher = GetDispatcher();
            if (!dispatcher) return;

            dispatcher->SendEvent(interface::CustomEvent::Refresh());
          },

          // Callback triggered on menu item click
          [this](const std::optional<model::Song>& active) {
            if (!active) return false;

            LOG("Handle on_click event on menu entry=", active->filepath.filename());

            if (!modified_playlist_.has_value() || modified_playlist_->IsEmpty()) {
              return false;
            }

            auto it = std::find_if(modified_playlist_->songs.begin(),
                                   modified_playlist_->songs.end(), [active](const model::Song& s) {
                                     return s.index == active->index && s.Compare(*active);
                                   });

            bool found = it != modified_playlist_->songs.end();

            ERROR_IF(!found, "Could not find song in modified playlist");

            if (found) {
              // Erase from structures
              modified_playlist_->songs.erase(it);
              menu_playlist_->Erase(*active);

              UpdateButtonState();
            }

            return true;
          })),

      message_{[this] {
                 // Message has expired, so UI must be refreshed to remove it from screen
                 if (auto dispatcher = GetDispatcher(); dispatcher) {
                   dispatcher->SendEvent(interface::CustomEvent::Refresh());
                 }
               },
               kMessageDuration} {
  url_input_ =
      std::make_unique<UrlInput>(std::string{kUrlLabel}, "Added to playlist",
                                 [this](const std::string& url) { return SubmitUrl(url); });

  // Songs from releases are listed just like those from any other playlist
  if (!search_cbs_.fetch_playlist && fetch_playlist_cb_) {
    search_cbs_.fetch_playlist = [fetch = fetch_playlist_cb_](const std::string& url,
                                                              std::vector<model::Song>& songs,
                                                              const std::atomic<bool>* cancel) {
      return fetch(url, songs, cancel, 0);
    };
  }

  browser_ = std::make_unique<ArtistBrowser>(
      dispatcher, search_cbs_,
      ArtistBrowser::PlaylistCallbacks{
          .contains = [this](const model::Song& song) { return ContainsSong(song); },
          .add = [this](const std::vector<model::Song>& songs) { AddSongs(songs); },
          .remove = [this](const std::vector<model::Song>& songs) { RemoveSongs(songs); },
          .back = [this] { ShowBrowser(false); },
      });

  CreateButtons();

  // Append all inner elements to have focus controlled by wrapper
  focus_ctl_.Append(*menu_files_.get(), *menu_playlist_.get());
  ShowSource(Source::Files);

  // Set default path to list files from
  base_path_ = menu_files_->actual().GetCurrentDir();
}

/* ********************************************************************************************** */

PlaylistDialog::~PlaylistDialog() {
  import_.Stop();
  browser_->Reset();
}

/* ********************************************************************************************** */

void PlaylistDialog::Open(const model::PlaylistOperation& operation) {
  // Always read files from default path again, as they may have changed since last time
  menu_files_->actual().RefreshList(base_path_);

  // Update internal cache
  curr_operation_ = operation;

  switch (curr_operation_.action) {
    case model::PlaylistOperation::Operation::None:
    case model::PlaylistOperation::Operation::Create: {
      // Making sure that playlist is empty, but keep index given by the playlist viewer
      int index = curr_operation_.playlist ? curr_operation_.playlist->index : -1;
      curr_operation_.playlist = model::Playlist{.index = index};
      break;
    }

    case model::PlaylistOperation::Operation::Modify:
      if (int i = 0; !curr_operation_.playlist->IsEmpty()) {
        for (auto& song : curr_operation_.playlist->songs) {
          song.index = i++;
        }
      }
      break;
  }

  modified_playlist_ = curr_operation_.playlist;

  // Clear playlist info
  rename_.editing = false;
  rename_.error.reset();
  menu_playlist_->SetEntries(modified_playlist_->songs);

  UpdateButtonState();

  Dialog::Open();
}

/* ********************************************************************************************** */

ftxui::Element PlaylistDialog::RenderImpl(const ftxui::Dimensions& curr_size) const {
  static constexpr int kPrefixOffset = 2;

  //! Lines used by everything else in dialog: title (with an empty line before and after it),
  //! message about saving playlist and button to save (with its border)
  static constexpr int kTitleLines = 3;
  static constexpr int kMessageLines = 1;
  static constexpr int kButtonLines = 3;

  //! Lines kept empty around dialog (one above and another below its border)
  static constexpr int kMarginLines = 2;

  int max_columns_per_menu = ((curr_size.dimx * 0.5f) / 2);

  // Menus must not use lines needed by the rest of dialog (as its size is rounded on its own,
  // button to save was shown without its text for some terminal sizes)
  // Dialog is also limited by terminal (when it is smaller than the minimum size from dialog)
  int dialog_lines = std::min(CalculateSize(curr_size).dimy, curr_size.dimy - kMarginLines);
  int available_lines =
      dialog_lines - kBorderSize - kTitleLines - kMessageLines - kButtonLines;
  int max_lines_menu = std::min(static_cast<int>(curr_size.dimy * 0.6f), available_lines);

  // Value is smaller here because of menu prefix
  menu_files_->SetMaxColumns(max_columns_per_menu - kPrefixOffset);
  menu_playlist_->SetMaxColumns(max_columns_per_menu - kPrefixOffset);

  std::string title;

  switch (curr_operation_.action) {
    case model::PlaylistOperation::Operation::None:
    case model::PlaylistOperation::Operation::Create:
      title = "Create Playlist";
      break;
    case model::PlaylistOperation::Operation::Modify:
      title = "Modify Playlist";
      break;
  }

  auto size_decorator = ftxui::size(ftxui::WIDTH, ftxui::EQUAL, max_columns_per_menu) |
                        ftxui::size(ftxui::HEIGHT, ftxui::EQUAL, max_lines_menu);

  // Left pane shows songs to add from the active source (files, YouTube URL or artist searched)
  bool source_focused =
      menu_files_->IsFocused() || url_input_->IsFocused() || browser_->IsFocused();
  url_input_->SetMaxColumns(max_columns_per_menu - kPrefixOffset);
  browser_->SetMaxColumns(max_columns_per_menu - kPrefixOffset);
  browser_->SetMaxLines(max_lines_menu - kBorderSize);

  ftxui::Element source_view = source_ == Source::Files ? menu_files_->Render()
                               : browsing_              ? browser_->Render()
                                                        : url_input_->Render();

  // Tab buttons are rendered in bold while pane is focused
  btn_files_->UpdateParentFocus(source_focused);
  btn_youtube_->UpdateParentFocus(source_focused);

  // Message is drawn in its own line (between panes and save button), centered as dialog title
  auto [message, message_style] = GetSaveMessage();

  constexpr auto focus_decorator = [](bool is_focused) {
    return is_focused ? ftxui::color(GetTheme().dialog.pane_border_focused)
                      : ftxui::color(GetTheme().dialog.pane_border);
  };

  return ftxui::vbox({
             ftxui::text(" "),
             ftxui::text(title) | ftxui::color(GetTheme().dialog.text) | ftxui::center |
                 ftxui::bold,
             ftxui::text(" "),

             ftxui::hbox({
                 ftxui::filler(),

                 ftxui::vbox({
                     ftxui::filler(),
                     // Using hbox as title, otherwise color will be applied incorrectly on border
                     ftxui::window(ftxui::hbox({btn_files_->Render(), btn_youtube_->Render()}),
                                   source_view) |
                         size_decorator | focus_decorator(source_focused),
                     ftxui::filler(),
                 }),

                 ftxui::filler(),

                 ftxui::vbox({
                     ftxui::filler(),
                     full_title_window(RenderPlaylistTitle(max_columns_per_menu),
                                       menu_playlist_->Render()) |
                         size_decorator | focus_decorator(menu_playlist_->IsFocused()),
                     ftxui::filler(),

                 }),

                 ftxui::filler(),

             }) | ftxui::center |
                 ftxui::flex_grow,

             ftxui::filler(),
             ftxui::text(message) | message_style | ftxui::center,
             ftxui::hbox({
                 ftxui::filler(),
                 btn_save_->Render(),
                 ftxui::filler(),
             }),
             ftxui::filler(),
         }) |
         ftxui::flex_grow;
}

/* ********************************************************************************************** */

bool PlaylistDialog::OnEventImpl(const ftxui::Event& event) {
  // Playlist import (or artist search) finishes in another thread, which asks for a refresh
  // (received as an event)
  import_.Finish();
  browser_->Update();

  // Text input should handle first, as it takes all characters
  if (url_input_->IsFocused() && url_input_->OnEvent(event)) return true;

  if (browser_->IsFocused() && browser_->OnEvent(event)) return true;

  // Menu should handle first
  if (menu_files_->IsFocused()) {
    if (menu_files_->OnEvent(event)) return true;

    if (event == keybinding::Navigation::Space) {
      LOG("Handle key to add file to playlist");
      menu_files_->OnClick();
      return true;
    }

    // Name is edited on playlist pane, so move focus to it
    if (event == keybinding::Playlist::Rename) {
      LOG("Handle key to rename playlist (from files)");
      focus_ctl_.SetFocus(kPlaylistPane);
      StartRename();
      return true;
    }
  }

  if (menu_playlist_->IsFocused()) {
    if (rename_.editing && OnRenameEvent(event)) return true;

    if (menu_playlist_->OnEvent(event)) return true;

    if (event == keybinding::Playlist::Rename) {
      LOG("Handle key to rename playlist");
      StartRename();
      return true;
    }

    if (event == keybinding::Navigation::Space || event == keybinding::Playlist::RemoveSong ||
        event == keybinding::Navigation::Delete) {
      LOG("Handle key to remove file from playlist");
      menu_playlist_->OnClick();
      return true;
    }
  }

  // Switch focus between menus (unless playlist name is being edited)
  if (!rename_.editing) {
    if (event == keybinding::Playlist::ShowFiles) {
      LOG("Handle key to show files");
      ShowSource(Source::Files);
      return true;
    }

    if (event == keybinding::Playlist::ShowYoutube) {
      LOG("Handle key to show YouTube URL input");
      ShowSource(Source::Youtube);
      return true;
    }

    if (event == keybinding::Navigation::Tab) {
      LOG("Handle key to focus next menu");
      focus_ctl_.FocusNext();
      return true;
    }

    if (event == keybinding::Navigation::TabReverse) {
      LOG("Handle key to focus previous menu");
      focus_ctl_.FocusPrevious();
      return true;
    }
  }

  // Let base class close this dialog, instead of focus controller removing focus from menu
  if (event == keybinding::Navigation::Escape) return false;

  // Otherwise, pass event to focus controller to handle and pass it along to focused element
  if (focus_ctl_.OnEvent(event)) {
    return true;
  }

  if (modified_playlist_.has_value() && btn_save_->IsActive() &&
      event == keybinding::Playlist::Save) {
    LOG("Handle key to save playlist");
    btn_save_->OnClick();
    return true;
  }

  return false;
}

/* ********************************************************************************************** */

bool PlaylistDialog::OnMouseEventImpl(ftxui::Event event) {
  const bool clicked = event.mouse().button == ftxui::Mouse::Left &&
                       event.mouse().motion == ftxui::Mouse::Released;

  // Mouse on hints from playlist pane: a click on one of them acts like its key
  Hint* hint_clicked = nullptr;

  for (auto* hint : {&hint_rename_, &hint_remove_, &hint_cancel_}) {
    hint->hovered = hint->visible && hint->box.Contain(event.mouse().x, event.mouse().y);
    if (hint->hovered && clicked) hint_clicked = hint;
  }

  if (hint_clicked) {
    LOG("Handle left click mouse event on hint=", hint_clicked->text);
    hint_clicked->hovered = false;

    if (hint_clicked == &hint_rename_) {
      StartRename();
    } else if (hint_clicked == &hint_remove_) {
      menu_playlist_->OnClick();
    } else {
      FinishRename(false);
    }

    return true;
  }

  // A click on name being edited places cursor on it
  if (rename_.editing && rename_.input.OnMouseEvent(event)) return true;

  // Mouse on playlist name (which is replaced by a text input while it is edited)
  name_hovered_ = !rename_.editing && name_box_.Contain(event.mouse().x, event.mouse().y);

  if (name_hovered_ && event.mouse().button == ftxui::Mouse::Left &&
      event.mouse().motion == ftxui::Mouse::Released) {
    LOG("Handle left click mouse event on playlist name");
    name_hovered_ = false;

    // Name is edited on playlist pane, so move focus to it
    focus_ctl_.SetFocus(kPlaylistPane);
    StartRename();
    return true;
  }

  if (btn_files_->OnMouseEvent(event)) return true;
  if (btn_youtube_->OnMouseEvent(event)) return true;

  if (focus_ctl_.OnMouseEvent(event)) return true;

  if (btn_save_->IsActive() && btn_save_->OnMouseEvent(event)) return true;

  return false;
}

/* ********************************************************************************************** */

void PlaylistDialog::OnOpen() {
  // do nothing
}

/* ********************************************************************************************** */

void PlaylistDialog::OnClose() {
  import_.Stop();
  mix_.reset();
  browser_->Reset();
  ShowBrowser(false);
  modified_playlist_.reset();
  rename_.editing = false;
  rename_.error.reset();
  name_hovered_ = false;
  for (auto* hint : {&hint_rename_, &hint_remove_, &hint_cancel_}) hint->hovered = false;
  btn_save_->Disable();
  message_.Hide();

  url_input_->Clear();
  ShowSource(Source::Files);
}

/* ********************************************************************************************** */

void PlaylistDialog::CreateButtons() {
  // Style for save button
  auto style = Button::Style{
      .colors = [] { return GetTheme().dialog.button; },
      .width = 16,
  };

  btn_save_ = Button::make_button_solid(
      std::string("Save"),
      [this]() {
        LOG("Handle callback for Playlist save button");
        if (modified_playlist_.has_value() && !modified_playlist_->name.empty() &&
            !modified_playlist_->IsEmpty()) {
          auto dispatcher = GetDispatcher();
          if (!dispatcher) return false;

          LOG("Sending modified playlist to be saved, playlist=", *modified_playlist_);
          auto event_save = interface::CustomEvent::SavePlaylistsToFile(*modified_playlist_);
          dispatcher->SendEvent(event_save);

          // Let user know that playlist was saved
          message_.Show("Saved ✓");

          // Update UI state
          curr_operation_.playlist = modified_playlist_;
          UpdateButtonState();
        }

        return true;
      },
      style, false);

  // Style for tab buttons (on the left pane border)
  auto tab_style = Button::Style{
      .colors = [] { return GetTheme().dialog.tab; },
      .delimiters = Button::Delimiters{" ", " "},
  };

  btn_files_ = Button::make_button_for_window(
      util::EventToString(keybinding::Playlist::ShowFiles) + ":files",
      [this]() {
        LOG("Handle callback for files tab button");
        ShowSource(Source::Files);
        return true;
      },
      tab_style);

  btn_youtube_ = Button::make_button_for_window(
      util::EventToString(keybinding::Playlist::ShowYoutube) + ":youtube",
      [this]() {
        LOG("Handle callback for YouTube tab button");
        ShowSource(Source::Youtube);
        return true;
      },
      tab_style);
}

/* ********************************************************************************************** */

void PlaylistDialog::StartRename() {
  rename_.input.SetText(modified_playlist_->name);
  rename_.editing = true;
  rename_.error.reset();
}

/* ********************************************************************************************** */

bool PlaylistDialog::OnRenameEvent(const ftxui::Event& event) {
  if (event == keybinding::Navigation::Return) {
    FinishRename(true);
    return true;
  }

  if (event == keybinding::Navigation::Escape) {
    LOG("Cancel rename, keeping name=", std::quoted(modified_playlist_->name));
    FinishRename(false);
    return true;
  }

  if (rename_.input.OnEvent(event)) {
    // Any change to the typed name makes the last error obsolete
    rename_.error.reset();
    return true;
  }

  return false;
}

/* ********************************************************************************************** */

void PlaylistDialog::FinishRename(bool keep_name) {
  if (keep_name) {
    std::string name = Trim(rename_.input.GetText());
    const auto& other_names = curr_operation_.other_names;

    if (name.empty()) {
      rename_.error = "Name can't be empty";
      return;
    }

    if (std::find(other_names.begin(), other_names.end(), name) != other_names.end()) {
      rename_.error = "Name already used";
      return;
    }

    LOG("Rename playlist from ", std::quoted(modified_playlist_->name), " to ", std::quoted(name));
    modified_playlist_->name = name;
    UpdateButtonState();
  }

  rename_.editing = false;
  rename_.error.reset();
}

/* ********************************************************************************************** */

ftxui::Element PlaylistDialog::RenderPlaylistTitle(int max_columns) const {
  hint_rename_.text = util::EventToString(keybinding::Playlist::Rename) + ":rename";
  hint_remove_.text = util::EventToString(keybinding::Playlist::RemoveSong) + ":remove";
  hint_cancel_.text = util::EventToString(keybinding::Navigation::Escape) + ":cancel";

  // Hints for the next possible actions on playlist (from the most to the least detailed one)
  std::vector<std::vector<Hint*>> hints;

  if (rename_.editing) {
    hints.push_back({&hint_cancel_});
  } else if (menu_playlist_->IsFocused()) {
    if (modified_playlist_.has_value() && !modified_playlist_->IsEmpty()) {
      hints.push_back({&hint_rename_, &hint_remove_});
    }

    hints.push_back({&hint_rename_});
  }

  std::string name = modified_playlist_.has_value() ? modified_playlist_->name : "";
  if (name.empty()) name = kUnnamed;

  // Border is split into: corner, space, title, space, line (at least one column), hint, corner
  static constexpr int kFixedColumns = 4;
  int title_columns = max_columns - kFixedColumns;

  // Prefer to show title instead of hint, when there is not enough space for both (while not
  // editing, the whole name should fit)
  int required =
      rename_.editing ? kMinTitleColumns : std::max(kMinTitleColumns, ftxui::string_width(name));

  // Use the first hint that fits along with title (as "[first second]")
  static constexpr int kBracketColumns = 2;
  ftxui::Elements hint;

  for (auto* candidate : {&hint_rename_, &hint_remove_, &hint_cancel_}) candidate->visible = false;

  for (const auto& candidate : hints) {
    int hint_columns = kBracketColumns + static_cast<int>(candidate.size());
    for (const auto* part : candidate) hint_columns += static_cast<int>(part->text.size());

    if (title_columns - hint_columns < required) continue;

    title_columns -= hint_columns;

    // With mouse over it, hint uses the same colors from a tab hovered on the other pane
    const auto& theme = GetTheme().dialog;

    hint.push_back(ftxui::text("["));

    for (auto* part : candidate) {
      if (part != candidate.front()) hint.push_back(ftxui::text(" "));

      part->visible = true;
      hint.push_back(ftxui::text(part->text) |
                     (part->hovered ? ftxui::bgcolor(theme.tab.focused.background) |
                                          ftxui::color(theme.tab.focused.foreground) |
                                          ftxui::inverted
                                    : ftxui::nothing) |
                     ftxui::reflect(part->box));
    }

    hint.push_back(ftxui::text("]"));
    break;
  }

  ftxui::Element title;

  if (rename_.editing) {
    title = rename_.input.Render(title_columns, true, std::string(kNamePlaceholder));
  } else {
    // With mouse over it, name uses the same colors from a tab hovered on the other pane
    const auto& theme = GetTheme().dialog;
    const auto style = name_hovered_ ? ftxui::bgcolor(theme.tab.focused.background) |
                                           ftxui::color(theme.tab.focused.foreground) |
                                           ftxui::inverted
                                     : ftxui::color(theme.pane_title);

    title = ftxui::text(name) | style | ftxui::size(ftxui::WIDTH, ftxui::LESS_THAN, title_columns) |
            ftxui::reflect(name_box_);
  }

  return ftxui::hbox({
      ftxui::text(" "),
      title,
      ftxui::text(" "),
      ftxui::filler(),
      ftxui::hbox(std::move(hint)) | ftxui::color(GetTheme().dialog.hint),
  });
}

/* ********************************************************************************************** */

std::pair<std::string, ftxui::Decorator> PlaylistDialog::GetSaveMessage() const {
  // Error from last attempt to rename playlist
  if (rename_.editing && rename_.error.has_value()) {
    return {"✗ " + *rename_.error, ftxui::color(GetTheme().dialog.error) | ftxui::bold};
  }

  // Confirmation after saving playlist
  if (auto text = message_.GetText(); text.has_value()) {
    return {*text, ftxui::bold};
  }

  // Reason why playlist cannot be saved yet
  if (!rename_.editing && modified_playlist_.has_value() && !btn_save_->IsActive()) {
    auto style = ftxui::color(GetTheme().dialog.hint);

    if (modified_playlist_->IsEmpty()) return {"Add a song to save", style};

    if (modified_playlist_->name.empty()) {
      return {"Name it to save (" + util::EventToString(keybinding::Playlist::Rename) + ")", style};
    }
  }

  return {"", ftxui::nothing};
}

/* ********************************************************************************************** */

void PlaylistDialog::ShowSource(Source source) {
  auto get_view = [this](Source s) -> Element& {
    if (s == Source::Files) return *menu_files_;
    if (browsing_) return *browser_;
    return *url_input_;
  };

  // Replace view on the left pane and focus it
  focus_ctl_.Replace(get_view(source_), get_view(source));
  focus_ctl_.SetFocus(kSourcePane);

  source_ = source;

  // Let user know when songs cannot be added from URL (before typing anything)
  if (source == Source::Youtube) {
    const auto label = IsSearchAvailable() ? kSearchLabel : kUrlLabel;
    url_input_->SetLabel(IsStreamAvailable() ? std::string{label} : std::string{kNoUrlLabel});
    url_input_->SetAction(IsSearchAvailable() ? "add/search" : "add");
  }

  // Update tab buttons
  bool show_files = source == Source::Files;
  show_files ? btn_files_->Select() : btn_files_->Unselect();
  show_files ? btn_youtube_->Unselect() : btn_youtube_->Select();
}

/* ********************************************************************************************** */

std::optional<std::string> PlaylistDialog::AddUrl(const std::string& url) {
  if (!modified_playlist_.has_value()) return "No playlist to add song to";

  if (!util::IsYoutubeUrl(url)) return "Not a YouTube URL";

  if (!IsStreamAvailable()) return "yt-dlp not found";

  model::Song new_song{
      .index = static_cast<int>(modified_playlist_->songs.size()),
      .stream_info = model::StreamInfo{.base_url = url},
  };

  bool duplicated =
      std::any_of(modified_playlist_->songs.begin(), modified_playlist_->songs.end(),
                  [&new_song](const model::Song& song) { return song.Compare(new_song); });

  if (duplicated) return "Already in playlist";

  LOG("Adding new song from URL=", std::quoted(url),
      " to modified playlist=", std::quoted(modified_playlist_->name));

  modified_playlist_->songs.emplace_back(new_song);
  menu_playlist_->Emplace(new_song);

  UpdateButtonState();

  return std::nullopt;
}

/* ********************************************************************************************** */

void PlaylistDialog::UpdateButtonState() {
  // Check for a few conditions before enabling the save button
  if (!modified_playlist_->name.empty() && !modified_playlist_->IsEmpty() &&
      modified_playlist_ != curr_operation_.playlist) {
    btn_save_->Enable();
  } else {
    btn_save_->Disable();
  }
}

/* ********************************************************************************************** */

UrlInput::Result PlaylistDialog::SubmitUrl(const std::string& text) {
  using Status = UrlInput::Result::Status;

  // Anything that does not look like a URL is the name of an artist to search
  const std::string url = Trim(text);
  const bool is_url =
      url.find("://") != std::string::npos || url.rfind("www.", 0) == 0 || util::IsYoutubeUrl(url);

  if (!is_url && IsSearchAvailable()) {
    if (url.empty()) return {Status::Rejected, "Type a URL or an artist"};
    if (!IsStreamAvailable()) return {Status::Rejected, "yt-dlp not found"};

    browser_->Search(url);
    ShowBrowser(true);
    return {Status::Pending, "Searching artist"};
  }

  if (!util::IsYoutubePlaylistUrl(url)) {
    // Channel is not a song, so let user pick from its videos, releases and playlists
    if (auto channel = util::GetYoutubeChannel(url); channel.has_value()) {
      if (!search_cbs_.fetch_channel_releases) return {Status::Rejected, "Cannot open channel"};
      if (!IsStreamAvailable()) return {Status::Rejected, "yt-dlp not found"};

      browser_->OpenChannel(*channel);
      ShowBrowser(true);
      return {Status::Pending, "Opening channel"};
    }

    auto error = AddUrl(url);
    return error ? UrlInput::Result{Status::Rejected, *error}
                 : UrlInput::Result{Status::Accepted, ""};
  }

  if (!modified_playlist_.has_value()) return {Status::Rejected, "No playlist to add songs to"};
  if (!fetch_playlist_cb_) return {Status::Rejected, "Cannot import playlist"};
  if (!IsStreamAvailable()) return {Status::Rejected, "yt-dlp not found"};

  if (import_.IsRunning()) return {Status::Rejected, "Already importing"};

  // Same mix submitted again continues from songs already listed
  const int skip = mix_.has_value() && mix_->url == url ? mix_->listed : 0;

  StartImport(url, skip);
  return {Status::Pending, skip > 0 ? "Importing more songs" : "Importing playlist"};
}

/* ********************************************************************************************** */

void PlaylistDialog::StartImport(const std::string& url, int skip) {
  LOG("Start importing songs from playlist URL=", std::quoted(url), " skip=", skip);

  import_.Start([this, fetch = fetch_playlist_cb_, url,
                 skip](const std::atomic<bool>* cancel) -> BackgroundJob::Result {
    std::vector<model::Song> songs;
    error::Code code = fetch(url, songs, cancel, skip);

    return [this, code, songs = std::move(songs), url, skip] {
      FinishImport(code, songs, url, skip);
    };
  });
}

/* ********************************************************************************************** */

void PlaylistDialog::FinishImport(error::Code code, std::vector<model::Song> songs,
                                  const std::string& url, int skip) {
  using Status = UrlInput::Result::Status;

  if (code != error::kSuccess || !modified_playlist_.has_value()) {
    // Let user know the reason (in a few words, as there is not much space for it)
    auto reason = [](error::Code error) {
      switch (error) {
        case error::kStreamFetcherNotFound:
          return "yt-dlp not found";
        case error::kStreamBlocked:
        case error::kStreamBlockedWithCookies:
          return "Refused by YouTube";
        case error::kStreamCookiesFailed:
          return "Cannot read cookies";
        case error::kStreamUnavailable:
          return "Playlist is not available";
        case error::kStreamTimedOut:
          return "Took too long to import";
        default:
          return "Cannot import playlist";
      }
    };

    url_input_->SetResult({Status::Rejected, reason(code)});
    return;
  }

  const int total = static_cast<int>(songs.size());
  const int added = AddSongs(std::move(songs));
  const int skipped = total - added;

  LOG("Imported songs from playlist, added=", added, " skipped=", skipped);

  std::string message = "Added " + std::to_string(added) + (added == 1 ? " song" : " songs");
  if (skipped > 0) message += ", " + std::to_string(skipped) + " skipped";

  // Mix never ends, so its next songs may be imported by submitting it again (until none is left)
  std::string again;

  if (util::IsYoutubeMixUrl(url) && total > 0) {
    mix_ = Mix{.url = url, .listed = skip + total};
    again = "load more";
  }

  url_input_->SetResult({.status = added > 0 ? Status::Accepted : Status::Rejected,
                         .message = added > 0 ? message : "No new songs to add",
                         .again = again});
}

/* ********************************************************************************************** */

int PlaylistDialog::AddSongs(std::vector<model::Song> songs) {
  if (!modified_playlist_.has_value()) return 0;

  int added = 0;

  for (auto& song : songs) {
    if (ContainsSong(song)) continue;

    song.index = static_cast<int>(modified_playlist_->songs.size());
    modified_playlist_->songs.emplace_back(song);
    menu_playlist_->Emplace(song);
    added++;
  }

  UpdateButtonState();
  return added;
}

/* ********************************************************************************************** */

void PlaylistDialog::RemoveSongs(const std::vector<model::Song>& songs) {
  if (!modified_playlist_.has_value()) return;

  auto& entries = modified_playlist_->songs;

  for (const auto& song : songs) {
    auto it = std::find_if(entries.begin(), entries.end(),
                           [&song](const model::Song& other) { return other.Compare(song); });
    if (it == entries.end()) continue;

    menu_playlist_->Erase(*it);
    entries.erase(it);
  }

  UpdateButtonState();
}

/* ********************************************************************************************** */

bool PlaylistDialog::ContainsSong(const model::Song& song) const {
  if (!modified_playlist_.has_value()) return false;

  const auto& entries = modified_playlist_->songs;
  return std::any_of(entries.begin(), entries.end(),
                     [&song](const model::Song& other) { return other.Compare(song); });
}

/* ********************************************************************************************** */

void PlaylistDialog::ShowBrowser(bool show) {
  if (browsing_ == show) return;

  // Replace view on the left pane (only when it is the one shown) and focus it
  if (source_ == Source::Youtube) {
    Element& current = browsing_ ? static_cast<Element&>(*browser_) : *url_input_;
    Element& next = show ? static_cast<Element&>(*browser_) : *url_input_;

    focus_ctl_.Replace(current, next);
    focus_ctl_.SetFocus(kSourcePane);
  }

  browsing_ = show;

  // Typed text is kept, so it can be changed to search again
  if (!show) url_input_->ClearFeedback();
}

}  // namespace interface
