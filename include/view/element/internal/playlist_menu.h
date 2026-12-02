/**
 * \file
 * \brief  Class for rendering a customized menu containing playlist entries
 */

#ifndef INCLUDE_VIEW_ELEMENT_INTERNAL_PLAYLIST_MENU_H_
#define INCLUDE_VIEW_ELEMENT_INTERNAL_PLAYLIST_MENU_H_

#include <memory>
#include <string>

#include "ftxui/component/event.hpp"
#include "ftxui/dom/elements.hpp"
#include "model/playlist.h"
#include "model/stream_info.h"
#include "view/element/internal/base_menu.h"
#include "view/element/style.h"
#include "view/element/text_animation.h"

#ifdef ENABLE_TESTS
namespace {
class SidebarTest;
}
#endif

namespace interface::internal {

class PlaylistMenu : public BaseMenu<PlaylistMenu> {
  friend class BaseMenu;

  //! Put together all possible styles for an entry in this component
  struct EntryStyles {
    struct State {
      MenuEntryOption normal;
      MenuEntryOption playing;
    };

    State playlist;
    State song;
  };

  //! A single menu entry (instead of using model::Playlist, wrap it with additional info)
  struct InternalPlaylist {
    bool collapsed;            //!< Collapse state
    model::Playlist playlist;  //!< Song playlist
  };

  //! Definition of menu content (list of menu entries)
  using InternalPlaylists = std::vector<InternalPlaylist>;

  //! Possible states for playlist entry collapse
  enum class CollapseState { Toggle, ForceOpen, ForceClose };

  //! Define a custom value for maximum number of columns used as icon
  static constexpr int GetMaxColumnsForIconImpl() { return 4; }

 public:
  //!< Callback definition for function that will be triggered when a menu entry is clicked/pressed
  using Callback = Callback<model::Playlist>;

  /**
   * @brief Construct a new FileMenu object
   * @param dispatcher Event dispatcher
   * @param force_refresh Callback function to update UI
   * @param on_click Callback function for click event on active entry
   */
  explicit PlaylistMenu(const std::shared_ptr<EventDispatcher>& dispatcher,
                        const TextAnimation::Callback& force_refresh, const Callback& on_click);

  /**
   * @brief Destroy Menu object
   */
  ~PlaylistMenu() override = default;

  //! Getter for all entries without internal state (not only the ones filtered by search)
  model::Playlists GetEntries() const;

  /**
   * @brief Replace URL from every song that uses the previous one (in all playlists)
   * @param replacement Previous URL and the one to use instead
   * @return true if any song was changed, otherwise false
   */
  bool ReplaceSongUrl(const model::UrlReplacement& replacement);

  /* ******************************************************************************************** */
  //! Mandatory API implementation
 private:
  //! Renders the element
  ftxui::Element RenderImpl();

  //! Handles an event (from mouse/keyboard)
  bool OnEventImpl(const ftxui::Event& event);

  //! Getter for menu entries size
  int GetSizeImpl() const;

  //! Getter for active entry as text (focused/selected)
  std::string GetActiveEntryAsTextImpl() const;

  //! Execute action on the active entry
  bool OnClickImpl();

  //! While on search mode, filter all entries to keep only those matching the given text
  void FilterEntriesBy(const std::string& text);

  /* ******************************************************************************************** */
  //! Setters and getters

  //! Save entries internally to render it as a menu
  void SetEntriesImpl(const model::Playlists& entries);

  //! Getter for entries
  InternalPlaylists GetEntriesImpl() const {
    return IsSearchEnabled() ? *filtered_entries_ : entries_;
  }

  //! Emplace a new entry
  void EmplaceImpl(const model::Playlist& entry);

  //! Update an existent entry or emplace as new one when can't find it
  void UpdateOrEmplaceImpl(const model::Playlist& entry);

  //! Erase an existing entry
  void EraseImpl(const model::Playlist& entry);

  //! Set song entry to be highlighted
  // NOTE: for this class, besides highlighting, the song is also updated
  // (because we may have fetched streaming information)
  bool SetEntryHighlightedImpl(const model::Song& entry);

  //! Reset highlighted entry
  void ResetHighlightImpl() { highlighted_.reset(); };

  //! Getter for active entry (focused/selected)
  std::optional<model::Playlist> GetActiveEntryImpl() const;

  //! Reset search mode (if enabled) and highlight the given entry
  void ResetSearchImpl() { filtered_entries_.reset(); }

  //! Toggle collapse state for playlist from current selected entry (on a song entry, only hiding
  //! songs is supported, which also selects the playlist entry)
  bool ToggleActivePlaylist(const CollapseState& state);

  //! Select the previous/next playlist entry, relative to the current selected entry
  bool SelectSiblingPlaylist(bool next);

  //! Getter for active playlist from default list (shuffle if selected is a song)
  std::optional<model::Playlist> GetActivePlaylistFromNormal() const;

  //! Getter for active playlist from search list (shuffle if selected is a song)
  std::optional<model::Playlist> GetActivePlaylistFromSearch() const;

  /* ******************************************************************************************** */
  //! Utils

  //! Update style for menu entries with colors from current theme (called before rendering)
  void UpdateStyleImpl();

  //! Create UI element for a single entry (playlist and song have different styles)
  ftxui::Element CreateEntry(int index, const std::string& text, bool is_highlighted,
                             bool is_playlist, bool show_playing_icon,
                             const std::string& suffix = "");

  //! Shuffle playlist based on given iterator
  model::Playlist ShufflePlaylist(const model::Playlist& playlist,
                                  const std::deque<model::Song>::const_iterator& it) const;

  /* ******************************************************************************************** */
  //! Variables
  InternalPlaylists entries_;  //!< List containing all parsed playlists

  //!< List containing only playlists (+ songs) matching the text from search
  std::optional<InternalPlaylists> filtered_entries_ = std::nullopt;

  //!< Index of song entry highlighted by owner
  std::optional<model::Song> highlighted_ = std::nullopt;

  Callback on_click_;  //!< Callback function to trigger when menu entry is clicked/pressed

  EntryStyles styles_;  //!< Style for each element inside this component (updated on render)

  /* ******************************************************************************************** */
  //! Friend class for testing purpose

#ifdef ENABLE_TESTS
  friend class ::SidebarTest;
#endif
};

}  // namespace interface::internal
#endif  // INCLUDE_VIEW_ELEMENT_INTERNAL_PLAYLIST_MENU_H_
