#include "view/element/internal/playlist_menu.h"

#include <deque>

#include "ftxui/component/component.hpp"
#include "ftxui/dom/elements.hpp"
#include "model/playlist.h"
#include "util/formatter.h"
#include "util/logger.h"
#include "view/base/keybinding.h"

namespace interface {
namespace internal {

namespace {

//! Set position of each song in playlist, so the same song can be listed (and highlighted) twice
model::Playlist WithSongPositions(model::Playlist playlist) {
  int position = 0;
  for (auto& song : playlist.songs) song.index = position++;

  return playlist;
}

//! Check if song entry from playlist is the one being played (by position, when available)
bool IsSameEntry(const model::Song& playing, const model::Song& entry) {
  if (playing.index.has_value() && entry.index.has_value()) return playing.index == entry.index;

  return playing.Compare(entry);
}

}  // namespace

PlaylistMenu::PlaylistMenu(const std::shared_ptr<EventDispatcher>& dispatcher,
                           const TextAnimation::Callback& force_refresh, const Callback& on_click)
    : BaseMenu(dispatcher, force_refresh), on_click_{on_click} {}

/* ********************************************************************************************** */

model::Playlists PlaylistMenu::GetEntries() const {
  // Get list of entries without internal state (always all of them, as search only filters what is
  // shown, while entries are saved to file)
  model::Playlists playlists;
  playlists.reserve(entries_.size());

  for (const auto& entry : entries_) playlists.emplace_back(entry.playlist);
  return playlists;
}

/* ********************************************************************************************** */

bool PlaylistMenu::ReplaceSongUrl(const model::UrlReplacement& replacement) {
  bool replaced = false;

  auto replace = [&replacement, &replaced](InternalPlaylists& entries) {
    for (auto& entry : entries) {
      for (auto& song : entry.playlist.songs) {
        if (song.stream_info.has_value() && song.stream_info->base_url == replacement.previous) {
          song.stream_info->base_url = replacement.current;
          replaced = true;
        }
      }
    }
  };

  // Entries filtered by search are copies, so they must be changed as well
  replace(entries_);
  if (filtered_entries_.has_value()) replace(*filtered_entries_);

  return replaced;
}

/* ********************************************************************************************** */

void PlaylistMenu::UpdateStyleImpl() {
  const auto& theme = GetTheme().menu;

  styles_ = EntryStyles{
      .playlist =
          EntryStyles::State{
              .normal = Colored(theme.playlist, /*bold=*/true),
              .playing = Colored(theme.playlist_playing, /*bold=*/true),
          },
      .song =
          EntryStyles::State{
              .normal = Colored(theme.song),
              .playing = Colored(theme.song_playing),
          },
  };
}

/* ********************************************************************************************** */

ftxui::Element PlaylistMenu::RenderImpl() {
  ftxui::Elements menu_entries;
  menu_entries.reserve(GetSize() + 1);  // Entries size + filler element

  InternalPlaylists const* tmp = IsSearchEnabled() ? std::addressof(*filtered_entries_) : &entries_;
  int index = 0;

  // Fill list with entries
  for (const auto& entry : *tmp) {
    bool is_highlighted = highlighted_ ? highlighted_->playlist == entry.playlist.name : false;

    // Add playlist (with icon for playing only when its songs are not shown, otherwise icon is
    // shown on the song that is playing)
    menu_entries.push_back(CreateEntry(index++, entry.playlist.name, is_highlighted, true,
                                       is_highlighted && !entry.collapsed,
                                       " [" + std::to_string(entry.playlist.songs.size()) + "]"));

    if (!entry.collapsed) continue;

    // Add songs
    for (const auto& song : entry.playlist.songs) {
      is_highlighted = highlighted_ ? highlighted_->playlist == entry.playlist.name &&
                                          IsSameEntry(*highlighted_, song)
                                    : false;
      menu_entries.push_back(
          CreateEntry(index++, song.GetTitle(), is_highlighted, false, is_highlighted));
    }
  }

  // Let user know that search did not match anything
  if (IsSearchEnabled() && menu_entries.empty()) {
    menu_entries.push_back(RenderNoMatches());
  }

  // Let user know how to create the first playlist
  if (!IsSearchEnabled() && menu_entries.empty()) {
    menu_entries.push_back(RenderPlaceholder(
        "No playlists, press " + util::EventToString(keybinding::Playlist::Create) + " to create"));
  }

  // Box is the whole space for entries (even when empty), so mouse wheel works anywhere on it
  ftxui::Elements content{ftxui::vbox(menu_entries) | ftxui::vscroll_indicator | ftxui::yframe |
                          ftxui::yflex_grow | ftxui::reflect(Box())};

  // Append search box, if enabled
  if (IsSearchEnabled()) {
    content.push_back(RenderSearch());
    content.push_back(ftxui::text(""));
  }

  return ftxui::vbox(content) | ftxui::yframe | ftxui::flex;
}

/* ********************************************************************************************** */

bool PlaylistMenu::OnEventImpl(const ftxui::Event& event) {
  using Keybind = keybinding::Navigation;

  // Collapse menu to hide songs from playlist
  if (event == Keybind::ArrowLeft || event == Keybind::Left) {
    return ToggleActivePlaylist(CollapseState::ForceClose);
  }

  // Collapse menu to show songs from playlist
  if (event == Keybind::ArrowRight || event == Keybind::Right) {
    return ToggleActivePlaylist(CollapseState::ForceOpen);
  }

  // Toggle collapse state from menu
  if (event == Keybind::Space) {
    return ToggleActivePlaylist(CollapseState::Toggle);
  }

  // Select playlist above/below the selected entry
  if (event == keybinding::Playlist::PreviousPlaylist) {
    return SelectSiblingPlaylist(/*next=*/false);
  }

  if (event == keybinding::Playlist::NextPlaylist) {
    return SelectSiblingPlaylist(/*next=*/true);
  }

  // Show songs from playlist playing and select the song playing
  if (event == keybinding::Playlist::JumpToPlaying && highlighted_.has_value()) {
    SetFollowPlaying(true);
    return SetEntryHighlightedImpl(model::Song{*highlighted_});
  }

  // Enable search mode
  if (!IsSearchEnabled() && event == keybinding::Navigation::EnableSearch) {
    EnableSearch();
    return true;
  }

  return false;
}

/* ********************************************************************************************** */

int PlaylistMenu::GetSizeImpl() const {
  int size = 0;

  const InternalPlaylists* const tmp =
      IsSearchEnabled() ? std::addressof(*filtered_entries_) : &entries_;

  for (const auto& entry : *tmp) {
    // playlist name + songs size
    size += 1 + (entry.collapsed ? entry.playlist.songs.size() : 0);
  }

  return size;
}

/* ********************************************************************************************** */

std::string PlaylistMenu::GetActiveEntryAsTextImpl() const {
  int count = 0;
  int selected = GetSelected();

  const InternalPlaylists* const tmp =
      IsSearchEnabled() ? std::addressof(*filtered_entries_) : &entries_;

  for (const auto& entry : *tmp) {
    if (count == selected) return entry.playlist.name;

    // Already checked playlist index, so increment count
    ++count;

    // Just skip if playlist is not collapsed
    if (!entry.collapsed) continue;

    for (const auto& song : entry.playlist.songs) {
      if (count == selected) return song.GetTitle();

      // Already checked song index, so increment count
      ++count;
    }
  }

  ERROR("Could not find an active entry");
  return "";
}

/* ********************************************************************************************** */

bool PlaylistMenu::OnClickImpl() {
  auto active = IsSearchEnabled() ? GetActivePlaylistFromSearch() : GetActivePlaylistFromNormal();

  if (!active.has_value()) return false;

  // Song played from it must be selected once it starts (which may be notified right away)
  const bool follow = IsFollowingPlaying();
  SetFollowPlaying(true);

  if (on_click_(active)) return true;

  SetFollowPlaying(follow);
  return false;
}

/* ********************************************************************************************** */

void PlaylistMenu::FilterEntriesBy(const std::string& text) {
  // Do not even try to filter
  if (text.empty()) {
    filtered_entries_ = entries_;
    return;
  }

  filtered_entries_->clear();

  // Filter entries (try to match any of these: playlist title or song title)
  for (const auto& entry : entries_) {
    bool contains_text = util::contains(entry.playlist.name, text);

    // Create temporary playlist
    InternalPlaylist tmp{
        .collapsed = true,
        .playlist = model::Playlist{.index = entry.playlist.index, .name = entry.playlist.name},
    };

    // Append only filtered songs
    for (const auto& song : entry.playlist.songs) {
      if (util::contains(song.GetTitle(), text)) {
        tmp.playlist.songs.push_back(song);
        contains_text = true;
      }
    }

    // Only add if playlist name or song (artist/title) contains the given text
    if (contains_text) filtered_entries_->push_back(tmp);
  }
}

/* ********************************************************************************************** */

void PlaylistMenu::SetEntriesImpl(const model::Playlists& entries) {
  LOG("Set a new list of entries with size=", entries.size());
  if (!entries_.empty()) entries_.clear();

  entries_.reserve(entries.size());

  int count = 0;
  for (const auto& playlist : entries) {
    auto tmp = InternalPlaylist{
        .collapsed = false,
        .playlist = WithSongPositions(model::Playlist{
            .index = count++,
            .name = playlist.name,
            .songs = playlist.songs,
        }),
    };
    entries_.push_back(tmp);
  }
}

/* ********************************************************************************************** */

void PlaylistMenu::EmplaceImpl(const model::Playlist& entry) {
  LOG("Emplace a new entry to list");
  model::Playlist new_entry = model::Playlist{
      .index = static_cast<int>(entries_.size()),
      .name = entry.name,
      .songs = entry.songs,
  };

  entries_.emplace_back(InternalPlaylist{
      .collapsed = false,
      .playlist = WithSongPositions(new_entry),
  });
}

/* ********************************************************************************************** */

void PlaylistMenu::UpdateOrEmplaceImpl(const model::Playlist& entry) {
  LOG("Update/emplace entry to list");
  bool found = false;

  for (auto& internal_entry : entries_) {
    // If modified playlist is based on an existing one, just replace it
    if (internal_entry.playlist.index == entry.index) {
      LOG("Changing old playlist=", internal_entry.playlist, " to new playlist=", entry);
      internal_entry.playlist = WithSongPositions(entry);
      found = true;
      break;
    }
  }

  // Otherwise, create a new entry for it
  if (!found) {
    LOG("Could not find a matching playlist, so create a new one");
    entries_.emplace_back(InternalPlaylist{
        .collapsed = false,
        .playlist = WithSongPositions(entry),
    });
  }
}

/* ********************************************************************************************** */

void PlaylistMenu::EraseImpl(const model::Playlist& entry) {
  LOG("Attempt to erase an entry with value=", entry);
  auto it = std::find_if(entries_.begin(), entries_.end(),
                         [&entry](const InternalPlaylist& p) { return p.playlist == entry; });

  if (it != entries_.end()) {
    LOG("Found matching entry, erasing it, entry=", it->playlist);
    entries_.erase(it);
  }
}

/* ********************************************************************************************** */

bool PlaylistMenu::SetEntryHighlightedImpl(const model::Song& entry) {
  int index = 0;
  int count = 0;
  bool found = false;

  for (auto& tmp : entries_) {
    // Count playlist name
    if (!found) ++index;
    ++count;

    if (tmp.playlist.name != entry.playlist) {
      // Count all songs from this playlist
      if (tmp.collapsed) {
        index += !found ? tmp.playlist.songs.size() : 0;
        count += tmp.playlist.songs.size();
      }

      // As the playlist does not match, we just skip it
      continue;
    }

    for (auto& song : tmp.playlist.songs) {
      // Check if it is the same entry (by position in playlist, or by streaming URL or filepath)
      if (!found && IsSameEntry(entry, song)) {
        // Show songs from playlist only when song playing is selected (otherwise, entries would
        // move under the one selected by user)
        if (IsFollowingPlaying()) tmp.collapsed = true;

        // From now on, we cannot increment index anymore
        highlighted_ = entry;
        song = entry;
        found = true;
      }

      // Only increment if did not find song yet
      if (!found) ++index;
      ++count;
    }
  }

  if (!found) {
    LOG("Could not find entry to highlight");
    return false;
  }

  // Select song playing, unless user moved away from it (e.g. to pick another song), in which case
  // entries are not changed
  if (!IsFollowingPlaying()) return true;

  // Resize boxes vector
  auto& boxes = GetBoxes();
  boxes.resize(count);

  ResetState(index);

  // And check for animation effect
  UpdateActiveEntry();

  return true;
}

/* ********************************************************************************************** */

std::optional<model::Playlist> PlaylistMenu::GetActiveEntryImpl() const {
  int count = 0;
  int selected = GetSelected();

  const InternalPlaylists* const tmp =
      IsSearchEnabled() ? std::addressof(*filtered_entries_) : &entries_;

  for (const auto& entry : *tmp) {
    // Selected index is the playlist itself, so just return
    if (count == selected) return entry.playlist;

    // Already checked playlist index, so increment count
    ++count;

    if (!entry.collapsed) continue;

    // Otherwise, selected index may be pointing to a song entry
    for (auto it = entry.playlist.songs.begin(); it != entry.playlist.songs.end(); ++it, ++count) {
      if (count == selected) {
        // Get full playlist
        return entry.playlist;
      }
    }
  }

  return std::nullopt;
}

/* ********************************************************************************************** */

bool PlaylistMenu::ToggleActivePlaylist(const CollapseState& state) {
  if (IsSearchEnabled()) return false;

  int selected = *GetSelected();
  int header = 0;  // Index of playlist entry owning the selected entry

  InternalPlaylist* internal_playlist = nullptr;

  for (auto& entry : entries_) {
    int songs = entry.collapsed ? static_cast<int>(entry.playlist.songs.size()) : 0;

    // Selected entry is either the playlist itself or one of its songs
    if (selected <= header + songs) {
      internal_playlist = &entry;
      break;
    }

    header += 1 + songs;
  }

  if (!internal_playlist) return false;

  // On a song entry, only hiding songs is supported (and then playlist entry gets selected)
  bool is_song = selected != header;
  if (is_song && state != CollapseState::ForceClose) return false;

  if (state == CollapseState::Toggle ||
      (state == CollapseState::ForceOpen && !internal_playlist->collapsed) ||
      (state == CollapseState::ForceClose && internal_playlist->collapsed)) {
    internal_playlist->collapsed = !internal_playlist->collapsed;
    LOG(internal_playlist->collapsed ? "Show" : "Hide",
        " collapsed playlist=", std::quoted(internal_playlist->playlist.name));

    if (is_song) *GetSelected() = *GetFocused() = header;

    // Resize vector of boxes to new size and check if must enable text animation
    Clamp();
    UpdateActiveEntry();
  }

  return true;
}

/* ********************************************************************************************** */

bool PlaylistMenu::SelectSiblingPlaylist(bool next) {
  const InternalPlaylists* const tmp =
      IsSearchEnabled() ? std::addressof(*filtered_entries_) : &entries_;

  int selected = *GetSelected();
  int header = 0;  // Index of each playlist entry

  std::optional<int> target;

  for (const auto& entry : *tmp) {
    if (next && header > selected) {
      target = header;
      break;
    }

    // Keep the last playlist entry above the selected one
    if (!next && header < selected) target = header;

    header += 1 + (entry.collapsed ? static_cast<int>(entry.playlist.songs.size()) : 0);
  }

  if (!target.has_value()) return false;

  *GetSelected() = *GetFocused() = *target;
  UpdateActiveEntry();

  return true;
}

/* ********************************************************************************************** */

std::optional<model::Playlist> PlaylistMenu::GetActivePlaylistFromNormal() const {
  int count = 0;
  int selected = GetSelected();

  for (const auto& entry : entries_) {
    // Selected index is the playlist itself, so just return
    if (count == selected) return entry.playlist;

    // Already checked playlist index, so increment count
    ++count;

    if (!entry.collapsed) continue;

    // Otherwise, selected index may be pointing to a song entry
    for (auto it = entry.playlist.songs.begin(); it != entry.playlist.songs.end(); ++it, ++count) {
      // Selected index is a song from this playlist
      if (count == selected) {
        return ShufflePlaylist(entry.playlist, it);
      }
    }
  }

  return std::nullopt;
}

/* ********************************************************************************************** */

std::optional<model::Playlist> PlaylistMenu::GetActivePlaylistFromSearch() const {
  // Do not even try
  if (!IsSearchEnabled()) return std::nullopt;

  // Playlist values from search
  int playlist_index = -1;
  std::string song_title;

  int count = 0;
  int selected = GetSelected();

  // Find original playlist index to query later in original list
  for (const auto& entry : *filtered_entries_) {
    // Selected index is the playlist itself, so just return
    if (count == selected) {
      playlist_index = entry.playlist.index;
      break;
    }

    // Already checked playlist index, so increment count
    ++count;

    if (!entry.collapsed) continue;

    // Otherwise, selected index may be pointing to a song entry
    for (auto it = entry.playlist.songs.begin(); it != entry.playlist.songs.end(); ++it, ++count) {
      // Selected index is a song from this playlist
      if (count == selected) {
        playlist_index = entry.playlist.index;
        song_title = it->GetTitle();
        break;
      }
    }

    // Just get out
    if (playlist_index != -1) break;
  }

  // With these values, find playlist in the original list of entries
  for (const auto& entry : entries_) {
    if (playlist_index != -1 && playlist_index == entry.playlist.index && song_title.empty()) {
      return entry.playlist;
    }

    if (playlist_index > entry.playlist.index) continue;

    // Otherwise, selected index may be pointing to a song entry
    for (auto it = entry.playlist.songs.begin(); it != entry.playlist.songs.end(); ++it) {
      if (playlist_index != -1 && playlist_index == entry.playlist.index &&
          it->GetTitle() == song_title) {
        return ShufflePlaylist(entry.playlist, it);
      }
    }
  }

  return std::nullopt;
}

/* ********************************************************************************************** */

ftxui::Element PlaylistMenu::CreateEntry(int index, const std::string& text, bool is_highlighted,
                                         bool is_playlist, bool show_playing_icon,
                                         const std::string& suffix) {
  using ftxui::EQUAL;
  using ftxui::WIDTH;

  auto max_size = GetMaxColumns() ? ftxui::size(WIDTH, EQUAL, GetMaxColumns()) : ftxui::nothing;

  auto& boxes = GetBoxes();

  bool is_focused = (index == *GetFocused());
  bool is_selected = (index == *GetSelected());

  const auto& type = is_playlist
                         ? (is_highlighted ? styles_.playlist.playing : styles_.playlist.normal)
                         : (is_highlighted ? styles_.song.playing : styles_.song.normal);

  auto prefix = RenderPrefix(is_selected, show_playing_icon);

  // Songs are indented, to show they belong to the playlist above them
  const std::string indent{!is_playlist ? "  " : ""};

  ftxui::Decorator style = is_selected ? (is_focused ? type.selected_focused : type.selected)
                                       : (is_focused ? type.focused : type.normal);

  auto focus_management = is_focused ? ftxui::select : ftxui::nothing;

  // In case of entry text too long, animation thread will be running, so we gotta take the
  // text content from there (any other entry too long is cut, ending with an ellipsis, but
  // keeping its suffix)
  static constexpr int kScrollColumns = 1;  // Used by scroll indicator, at the right of menu

  const int extra_columns =
      ftxui::string_width(indent) + ftxui::string_width(suffix) + kScrollColumns;

  auto entry_text =
      ftxui::text(IsAnimationRunning() && is_selected ? GetTextFromAnimation()
                                                      : FitText(text, extra_columns) + suffix);

  return ftxui::hbox({
             prefix,
             ftxui::text(indent) | style,
             entry_text | style | ftxui::xflex,
         }) |
         max_size | focus_management | ftxui::reflect(boxes[index]);
}

/* ********************************************************************************************** */

model::Playlist PlaylistMenu::ShufflePlaylist(
    const model::Playlist& playlist, const std::deque<model::Song>::const_iterator& it) const {
  // Do nothing
  if (it == playlist.songs.end()) {
    return playlist;
  }

  // Shuffle playlist based on selected song
  model::Playlist tmp{
      .index = playlist.index,
      .name = playlist.name,
      .songs = std::deque<model::Song>(it, playlist.songs.end()),
  };

  tmp.songs.insert(tmp.songs.end(), playlist.songs.begin(), it);
  return tmp;
}

}  // namespace internal
}  // namespace interface
