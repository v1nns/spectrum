#include <gmock/gmock-matchers.h>
#include <gtest/gtest-message.h>
#include <gtest/gtest-test-part.h>
#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <memory>
#include <thread>
#include <vector>

#include "ftxui/component/component.hpp"
#include "ftxui/component/component_base.hpp"
#include "ftxui/component/event.hpp"
#include "ftxui/dom/node.hpp"
#include "ftxui/screen/screen.hpp"
#include "general/block.h"
#include "general/utils.h"
#include "gmock/gmock.h"
#include "mock/event_dispatcher_mock.h"
#include "mock/file_handler_mock.h"
#include "model/application_error.h"
#include "view/base/keybinding.h"
#include "view/block/sidebar.h"
#include "view/block/sidebar_content/list_directory.h"
#include "view/block/sidebar_content/playlist_viewer.h"
#include "view/element/text_animation.h"
#include "view/element/util.h"

namespace {

using ::testing::_;
using ::testing::AllOf;
using ::testing::AnyNumber;
using ::testing::DoAll;
using ::testing::Eq;
using ::testing::Field;
using ::testing::HasSubstr;
using ::testing::InSequence;
using ::testing::Invoke;
using ::testing::Not;
using ::testing::Return;
using ::testing::SaveArg;
using ::testing::SetArgReferee;
using ::testing::StrEq;
using ::testing::VariantWith;

//! Create custom matcher to compare only filename from std::filesystem::path
MATCHER_P(IsSameFilename, n, "") { return arg.filename() == n; }

//! Create custom matcher to compare filenames from songs in queue sent to player
MATCHER_P(IsQueueOf, filenames, "") {
  std::vector<std::filesystem::path> queue;
  for (const auto& song : arg.songs) queue.push_back(song.filepath.filename());

  return queue == filenames;
}

//! List of filenames
using Filenames = std::vector<std::filesystem::path>;

/**
 * @brief Tests with Sidebar class
 */
class SidebarTest : public ::BlockTest {
 protected:
  void SetUp() override {
    // Create a custom screen with fixed size (tall enough to list every file from test directory)
    screen = std::make_unique<ftxui::Screen>(38, 16);

    // Create mock for event dispatcher
    dispatcher = std::make_shared<EventDispatcherMock>();

    // Create mock for file handler
    EXPECT_CALL(*file_handler_mock_, ParsePlaylists(_)).WillOnce(Return(true));

    // Use test directory as base dir
    block = ftxui::Make<interface::Sidebar>(dispatcher, LISTDIR_PATH, file_handler_mock_);

    // Set this block as focused
    auto dummy = std::static_pointer_cast<interface::Block>(block);
    dummy->SetFocused(true);
  }

  /* ******************************************************************************************** */
  //! ListDirectory

  //! Getter for ListDirectory (necessary as inner variable is an unique_ptr)
  auto GetListDirectory() -> interface::ListDirectory* {
    auto sidebar = std::static_pointer_cast<interface::Sidebar>(block);
    return reinterpret_cast<interface::ListDirectory*>(
        sidebar->tab_elem_[interface::Sidebar::View::Files].get());
  }

  //! Getter for current playing file from ListDirectory
  auto GetCurrentPlaying() -> std::filesystem::path {
    return GetListDirectory()->curr_playing_.value();
  }

  //! Check if some file is highlighted (as playing) in ListDirectory
  bool IsFileHighlighted() {
    auto files = GetListDirectory();
    return files->curr_playing_.has_value() || files->menu_->actual().highlighted_.has_value();
  }

  //! Getter for files menu box from ListDirectory (only valid after rendering block)
  ftxui::Box GetFilesMenuBox() { return GetListDirectory()->menu_->Box(); }

  //! Getter for current dir from ListDirectory
  auto GetCurrentDir() -> std::filesystem::path { return GetListDirectory()->GetCurrentDir(); }

  //! Getter for filename from active entry in ListDirectory
  auto GetActiveFilename() -> std::filesystem::path {
    auto active = GetListDirectory()->menu_->GetActiveEntry();
    return active.has_value() ? active->filename() : std::filesystem::path{};
  }

  //! Hacky method to add new entry in files tab_item
  void EmplaceFile(const std::filesystem::path& entry) {
    auto files = GetListDirectory();
    files->menu_->Emplace(entry);
  }

  /* ******************************************************************************************** */
  //! PlaylistViewer

  //! Getter for PlaylistViewer (necessary as inner variable is an unique_ptr)
  auto GetPlaylistViewer() -> interface::PlaylistViewer* {
    auto sidebar = std::static_pointer_cast<interface::Sidebar>(block);
    return reinterpret_cast<interface::PlaylistViewer*>(
        sidebar->tab_elem_[interface::Sidebar::View::Playlist].get());
  }

  //! Check if some song is highlighted (as playing) in PlaylistViewer
  bool IsPlaylistSongHighlighted() {
    return GetPlaylistViewer()->menu_->actual().highlighted_.has_value();
  }

  //! Getter for selected entry index in playlists menu from PlaylistViewer
  int GetSelectedPlaylistEntry() { return *GetPlaylistViewer()->menu_->actual().GetSelected(); }

  //! Getter for playlists menu box from PlaylistViewer (only valid after rendering block)
  ftxui::Box GetPlaylistsMenuBox() { return GetPlaylistViewer()->menu_->Box(); }

  //! Check if there is an active entry in playlists menu from PlaylistViewer
  bool HasActivePlaylistEntry() { return GetPlaylistViewer()->menu_->GetActiveEntry().has_value(); }

  //! Getter for Modify button state
  bool IsModifyButtonActive() { return GetPlaylistViewer()->btn_modify_->IsActive(); }

  //! Getter for Delete button state
  bool IsDeleteButtonActive() { return GetPlaylistViewer()->btn_delete_->IsActive(); }

  //!< Mock for file handler
  std::shared_ptr<FileHandlerMock> file_handler_mock_ = std::make_shared<FileHandlerMock>();
};

/* ********************************************************************************************** */

/**
 * @brief Tests with original ListDirectory class
 */
class ListDirectoryCtorTest : public ::SidebarTest {
 protected:
  void SetUp() override {
    // Create mock for event dispatcher
    dispatcher = std::make_shared<EventDispatcherMock>();
  }
};

TEST_F(ListDirectoryCtorTest, CreateWithBadInitialPath) {
  // Setup expectation
  EXPECT_CALL(*dispatcher, SetApplicationError(Eq(error::kAccessDirFailed), _)).Times(0);

  // Use bad path as base dir, block will notify an error about not being to access it
  std::string source_dir{"/path/that/does/not/exist"};
  block = ftxui::Make<interface::Sidebar>(dispatcher, source_dir);

  // After this error, block should use current path to list files
  EXPECT_EQ(GetCurrentDir(), std::filesystem::current_path());
}

/* ********************************************************************************************** */

TEST_F(SidebarTest, InitialRender) {
  ftxui::Render(*screen, block->Render());

  std::string rendered = utils::FilterAnsiCommands(screen->ToString());

  std::string expected = R"(
╭ F1:files  F2:playlist ─────────────╮
│test                                │
│▶ ..                                │
│  audio_lyric_finder.cc             │
│  audio_player.cc                   │
│  block_file_info.cc                │
│  block_main_content.cc             │
│  block_media_player.cc             │
│  block_sidebar.cc                  │
│  CMakeLists.txt                    │
│  dialog_playlist.cc                │
│  driver_ffmpeg.cc                  │
│  driver_fftw.cc                    │
│  driver_ytdlp.cc                   │
│  general/                          │
╰────────────────────────────────────╯)";

  EXPECT_THAT(rendered, StrEq(expected));
}

/* ********************************************************************************************** */

TEST_F(SidebarTest, NavigateOnMenu) {
  block->OnEvent(ftxui::Event::ArrowDown);
  block->OnEvent(ftxui::Event::Tab);
  block->OnEvent(ftxui::Event::ArrowDown);
  block->OnEvent(ftxui::Event::TabReverse);
  block->OnEvent(ftxui::Event::ArrowDown);

  ftxui::Render(*screen, block->Render());

  std::string rendered = utils::FilterAnsiCommands(screen->ToString());

  std::string expected = R"(
╭ F1:files  F2:playlist ─────────────╮
│test                                │
│  ..                                │
│  audio_lyric_finder.cc             │
│  audio_player.cc                   │
│▶ block_file_info.cc                │
│  block_main_content.cc             │
│  block_media_player.cc             │
│  block_sidebar.cc                  │
│  CMakeLists.txt                    │
│  dialog_playlist.cc                │
│  driver_ffmpeg.cc                  │
│  driver_fftw.cc                    │
│  driver_ytdlp.cc                   │
│  general/                          │
╰────────────────────────────────────╯)";

  EXPECT_THAT(rendered, StrEq(expected));
}

/* ********************************************************************************************** */

TEST_F(SidebarTest, RenderWithNarrowWidth) {
  // Sidebar does not have enough room for its maximum columns, so entries must be truncated on
  // the right side (and never horizontally scrolled, which used to hide the cursor prefix)
  screen = std::make_unique<ftxui::Screen>(24, 8);

  block->OnEvent(ftxui::Event::ArrowDown);

  ftxui::Render(*screen, block->Render());

  std::string rendered = utils::FilterAnsiCommands(screen->ToString());

  std::string expected = R"(
╭ F1:files  F2:playlist╮
│test                  │
│  ..                  │
│▶ audio_lyric_finder.c│
│  audio_player.cc     │
│  block_file_info.cc  │
│  block_main_content.c│
╰──────────────────────╯)";

  EXPECT_THAT(rendered, StrEq(expected));
}

/* ********************************************************************************************** */

TEST_F(SidebarTest, NavigateWithAlternativeHomeEnd) {
  // Sequences sent by tmux (and other terminals) for End and Home keys
  auto end = interface::keybinding::Normalize(ftxui::Event::Special("\x1B[4~"));
  auto home = interface::keybinding::Normalize(ftxui::Event::Special("\x1B[1~"));

  EXPECT_EQ(end, ftxui::Event::End);
  EXPECT_EQ(home, ftxui::Event::Home);

  // Also check rxvt-style sequences
  EXPECT_EQ(interface::keybinding::Normalize(ftxui::Event::Special("\x1B[8~")), ftxui::Event::End);
  EXPECT_EQ(interface::keybinding::Normalize(ftxui::Event::Special("\x1B[7~")), ftxui::Event::Home);

  // Other events must remain untouched
  EXPECT_EQ(interface::keybinding::Normalize(ftxui::Event::ArrowDown), ftxui::Event::ArrowDown);
  EXPECT_EQ(interface::keybinding::Normalize(ftxui::Event::Character('4')),
            ftxui::Event::Character('4'));

  block->OnEvent(end);
  block->OnEvent(home);
  block->OnEvent(end);

  ftxui::Render(*screen, block->Render());

  std::string rendered = utils::FilterAnsiCommands(screen->ToString());

  EXPECT_THAT(rendered, HasSubstr("▶ "));
  EXPECT_THAT(rendered, Not(HasSubstr("▶ ..")));
}

/* ********************************************************************************************** */

TEST_F(SidebarTest, NavigateToMockDir) {
  block->OnEvent(ftxui::Event::End);
  block->OnEvent(ftxui::Event::ArrowUp);
  block->OnEvent(ftxui::Event::ArrowUp);
  block->OnEvent(ftxui::Event::ArrowUp);
  block->OnEvent(ftxui::Event::Return);

  ftxui::Render(*screen, block->Render());

  std::string rendered = utils::FilterAnsiCommands(screen->ToString());

  std::string expected = R"(
╭ F1:files  F2:playlist ─────────────╮
│mock                                │
│▶ ..                                │
│  analyzer_mock.h                   │
│  audio_control_mock.h              │
│  decoder_mock.h                    │
│  event_dispatcher_mock.h           │
│  file_handler_mock.h               │
│  html_parser_mock.h                │
│  interface_notifier_mock.h         │
│  lyric_finder_mock.h               │
│  playback_mock.h                   │
│  stream_fetcher_mock.h             │
│  url_fetcher_mock.h                │
│                                    │
╰────────────────────────────────────╯)";

  EXPECT_THAT(rendered, StrEq(expected));
}

/* ********************************************************************************************** */

TEST_F(SidebarTest, EnterOnSearchMode) {
  // Setup expectation for event disabling global mode
  EXPECT_CALL(*dispatcher, SendEvent(Field(&interface::CustomEvent::id,
                                           interface::CustomEvent::Identifier::DisableGlobalEvent)))
      .Times(1);

  block->OnEvent(ftxui::Event::Character('/'));

  ftxui::Render(*screen, block->Render());

  std::string rendered = utils::FilterAnsiCommands(screen->ToString());

  std::string expected = R"(
╭ F1:files  F2:playlist ─────────────╮
│test                                │
│▶ ..                                │
│  audio_lyric_finder.cc             │
│  audio_player.cc                   │
│  block_file_info.cc                │
│  block_main_content.cc             │
│  block_media_player.cc             │
│  block_sidebar.cc                  │
│  CMakeLists.txt                    │
│  dialog_playlist.cc                │
│  driver_ffmpeg.cc                  │
│  driver_fftw.cc                    │
│  driver_ytdlp.cc                   │
│Search:                             │
╰────────────────────────────────────╯)";

  EXPECT_THAT(rendered, StrEq(expected));
}

/* ********************************************************************************************** */

TEST_F(SidebarTest, SingleCharacterInSearchMode) {
  // Setup expectation for event disabling global mode
  EXPECT_CALL(*dispatcher, SendEvent(Field(&interface::CustomEvent::id,
                                           interface::CustomEvent::Identifier::DisableGlobalEvent)))
      .Times(1);

  std::string typed{"/e"};
  utils::QueueCharacterEvents(*block, typed);

  ftxui::Render(*screen, block->Render());

  std::string rendered = utils::FilterAnsiCommands(screen->ToString());

  std::string expected = R"(
╭ F1:files  F2:playlist ─────────────╮
│test                                │
│▶ audio_lyric_finder.cc             │
│  audio_player.cc                   │
│  block_file_info.cc                │
│  block_main_content.cc             │
│  block_media_player.cc             │
│  block_sidebar.cc                  │
│  CMakeLists.txt                    │
│  driver_ffmpeg.cc                  │
│  driver_fftw.cc                    │
│  driver_ytdlp.cc                   │
│  general/                          │
│  middleware_media_controller.cc    │
│Search:e                            │
╰────────────────────────────────────╯)";

  EXPECT_THAT(rendered, StrEq(expected));
}

/* ********************************************************************************************** */

TEST_F(SidebarTest, TextAndNavigateInSearchMode) {
  // Setup expectation for event disabling/enabling global mode
  EXPECT_CALL(*dispatcher, SendEvent(Field(&interface::CustomEvent::id,
                                           interface::CustomEvent::Identifier::DisableGlobalEvent)))
      .Times(1);

  EXPECT_CALL(*dispatcher, SendEvent(Field(&interface::CustomEvent::id,
                                           interface::CustomEvent::Identifier::EnableGlobalEvent)))
      .Times(1);

  std::string typed{"/mock"};
  utils::QueueCharacterEvents(*block, typed);
  block->OnEvent(ftxui::Event::Return);

  ftxui::Render(*screen, block->Render());

  std::string rendered = utils::FilterAnsiCommands(screen->ToString());

  std::string expected = R"(
╭ F1:files  F2:playlist ─────────────╮
│mock                                │
│▶ ..                                │
│  analyzer_mock.h                   │
│  audio_control_mock.h              │
│  decoder_mock.h                    │
│  event_dispatcher_mock.h           │
│  file_handler_mock.h               │
│  html_parser_mock.h                │
│  interface_notifier_mock.h         │
│  lyric_finder_mock.h               │
│  playback_mock.h                   │
│  stream_fetcher_mock.h             │
│  url_fetcher_mock.h                │
│                                    │
╰────────────────────────────────────╯)";

  EXPECT_THAT(rendered, StrEq(expected));
}

/* ********************************************************************************************** */

TEST_F(SidebarTest, NonExistentTextInSearchMode) {
  // Setup expectation for event disabling global mode
  EXPECT_CALL(*dispatcher, SendEvent(Field(&interface::CustomEvent::id,
                                           interface::CustomEvent::Identifier::DisableGlobalEvent)))
      .Times(1);

  std::string typed{"/inexistentfilename"};
  utils::QueueCharacterEvents(*block, typed);
  block->OnEvent(ftxui::Event::Return);

  ftxui::Render(*screen, block->Render());

  std::string rendered = utils::FilterAnsiCommands(screen->ToString());

  std::string expected = R"(
╭ F1:files  F2:playlist ─────────────╮
│test                                │
│  No matches                        │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│Search:inexistentfilename           │
╰────────────────────────────────────╯)";

  EXPECT_THAT(rendered, StrEq(expected));
}

/* ********************************************************************************************** */

TEST_F(SidebarTest, EnterAndExitSearchMode) {
  // Setup expectation for event disabling/enabling global mode
  EXPECT_CALL(*dispatcher, SendEvent(Field(&interface::CustomEvent::id,
                                           interface::CustomEvent::Identifier::DisableGlobalEvent)))
      .Times(1);

  EXPECT_CALL(*dispatcher, SendEvent(Field(&interface::CustomEvent::id,
                                           interface::CustomEvent::Identifier::EnableGlobalEvent)))
      .Times(1);

  block->OnEvent(ftxui::Event::Character('/'));
  block->OnEvent(ftxui::Event::Escape);

  ftxui::Render(*screen, block->Render());

  std::string rendered = utils::FilterAnsiCommands(screen->ToString());

  std::string expected = R"(
╭ F1:files  F2:playlist ─────────────╮
│test                                │
│▶ ..                                │
│  audio_lyric_finder.cc             │
│  audio_player.cc                   │
│  block_file_info.cc                │
│  block_main_content.cc             │
│  block_media_player.cc             │
│  block_sidebar.cc                  │
│  CMakeLists.txt                    │
│  dialog_playlist.cc                │
│  driver_ffmpeg.cc                  │
│  driver_fftw.cc                    │
│  driver_ytdlp.cc                   │
│  general/                          │
╰────────────────────────────────────╯)";

  EXPECT_THAT(rendered, StrEq(expected));
}

/* ********************************************************************************************** */

TEST_F(SidebarTest, EnterSearchModeTypeKeybindAndExit) {
  // Setup expectation for event disabling/enabling global mode
  EXPECT_CALL(*dispatcher, SendEvent(Field(&interface::CustomEvent::id,
                                           interface::CustomEvent::Identifier::DisableGlobalEvent)))
      .Times(1);
  EXPECT_CALL(*dispatcher, SendEvent(Field(&interface::CustomEvent::id,
                                           interface::CustomEvent::Identifier::EnableGlobalEvent)))
      .Times(1);

  std::string typed{"/q"};
  utils::QueueCharacterEvents(*block, typed);
  block->OnEvent(ftxui::Event::Escape);

  ftxui::Render(*screen, block->Render());

  std::string rendered = utils::FilterAnsiCommands(screen->ToString());

  std::string expected = R"(
╭ F1:files  F2:playlist ─────────────╮
│test                                │
│▶ ..                                │
│  audio_lyric_finder.cc             │
│  audio_player.cc                   │
│  block_file_info.cc                │
│  block_main_content.cc             │
│  block_media_player.cc             │
│  block_sidebar.cc                  │
│  CMakeLists.txt                    │
│  dialog_playlist.cc                │
│  driver_ffmpeg.cc                  │
│  driver_fftw.cc                    │
│  driver_ytdlp.cc                   │
│  general/                          │
╰────────────────────────────────────╯)";

  EXPECT_THAT(rendered, StrEq(expected));
}

/* ********************************************************************************************** */

TEST_F(SidebarTest, ClearSongInfoOnAllTabs) {
  std::filesystem::path file{LISTDIR_PATH + std::string("/audio_player.cc")};
  model::Playlists data{{model::Playlist{
      .index = 0,
      .name = "Chill mix",
      .songs = {model::Song{.filepath = file}},
  }}};

  EXPECT_CALL(*file_handler_mock_, ParsePlaylists(_))
      .WillRepeatedly(DoAll(SetArgReferee<0>(data), Return(true)));
  EXPECT_CALL(*file_handler_mock_, SavePlaylists(_)).WillRepeatedly(Return(true));

  auto sidebar = std::static_pointer_cast<interface::Sidebar>(block);
  auto update_song = interface::CustomEvent::UpdateSongInfo(
      model::Song{.filepath = file, .playlist = "Chill mix"});
  auto clear_song = interface::CustomEvent::ClearSongInfo();

  // Load playlists, then show files tab again
  block->OnEvent(ftxui::Event::F2);
  block->OnEvent(ftxui::Event::F1);

  // Song from playlist is highlighted on both tabs
  sidebar->OnCustomEvent(update_song);
  ASSERT_TRUE(IsFileHighlighted());
  ASSERT_TRUE(IsPlaylistSongHighlighted());

  // Song stops while files tab is active: playlist tab must not keep highlighting it
  sidebar->OnCustomEvent(clear_song);
  EXPECT_FALSE(IsFileHighlighted());
  EXPECT_FALSE(IsPlaylistSongHighlighted());

  // Same thing while playlist tab is active: files tab must not keep highlighting it
  block->OnEvent(ftxui::Event::F2);
  sidebar->OnCustomEvent(update_song);
  ASSERT_TRUE(IsFileHighlighted());
  ASSERT_TRUE(IsPlaylistSongHighlighted());

  sidebar->OnCustomEvent(clear_song);
  EXPECT_FALSE(IsFileHighlighted());
  EXPECT_FALSE(IsPlaylistSongHighlighted());
}

/* ********************************************************************************************** */

TEST_F(SidebarTest, HighlightSameSongListedTwiceInPlaylist) {
  std::filesystem::path song_a{LISTDIR_PATH + std::string("/audio_player.cc")};
  std::filesystem::path song_b{LISTDIR_PATH + std::string("/block_sidebar.cc")};
  model::Playlists data{{model::Playlist{
      .index = 0,
      .name = "Repeated",
      .songs = {model::Song{.filepath = song_a}, model::Song{.filepath = song_b},
                model::Song{.filepath = song_a}},
  }}};

  EXPECT_CALL(*file_handler_mock_, ParsePlaylists(_))
      .WillRepeatedly(DoAll(SetArgReferee<0>(data), Return(true)));
  EXPECT_CALL(*file_handler_mock_, SavePlaylists(_)).WillRepeatedly(Return(true));

  // Load playlists
  block->OnEvent(ftxui::Event::F2);

  // Player sends position of song in playlist, so the second entry for the same file is highlighted
  // (menu entries: playlist name, then each song)
  auto sidebar = std::static_pointer_cast<interface::Sidebar>(block);
  sidebar->OnCustomEvent(interface::CustomEvent::UpdateSongInfo(
      model::Song{.index = 2, .filepath = song_a, .playlist = "Repeated"}));

  EXPECT_EQ(GetSelectedPlaylistEntry(), 3);
}

/* ********************************************************************************************** */

TEST_F(SidebarTest, ShowIconOnEntryPlaying) {
  std::filesystem::path file{LISTDIR_PATH + std::string("/audio_player.cc")};
  model::Playlists data{{
      model::Playlist{.index = 0, .name = "Chill mix", .songs = {model::Song{.filepath = file}}},
      model::Playlist{.index = 1, .name = "Lofi", .songs = {model::Song{.filepath = file}}},
  }};

  EXPECT_CALL(*file_handler_mock_, ParsePlaylists(_))
      .WillRepeatedly(DoAll(SetArgReferee<0>(data), Return(true)));
  EXPECT_CALL(*file_handler_mock_, SavePlaylists(_)).WillRepeatedly(Return(true));

  auto render = [this]() {
    screen->Clear();
    ftxui::Render(*screen, block->Render());
    return utils::FilterAnsiCommands(screen->ToString());
  };

  // Load playlists, then show files tab again
  block->OnEvent(ftxui::Event::F2);
  block->OnEvent(ftxui::Event::F1);

  auto sidebar = std::static_pointer_cast<interface::Sidebar>(block);
  sidebar->OnCustomEvent(interface::CustomEvent::UpdateSongInfo(
      model::Song{.filepath = file, .playlist = "Chill mix"}));

  // File playing is the selected one, so it is shown with the icon for selected entry
  EXPECT_THAT(render(), HasSubstr("▶ audio_player.cc"));

  // After selecting any other file, the one playing is shown with its own icon
  block->OnEvent(ftxui::Event::ArrowDown);
  EXPECT_THAT(render(), HasSubstr("♪ audio_player.cc"));

  // Same thing for playlist
  block->OnEvent(ftxui::Event::F2);
  EXPECT_THAT(render(), HasSubstr("▶ Chill mix [1]"));

  block->OnEvent(ftxui::Event::ArrowDown);
  EXPECT_THAT(render(), HasSubstr("♪ Chill mix [1]"));

  // With songs from playlist shown, icon goes to the song that is playing
  block->OnEvent(ftxui::Event::ArrowUp);
  block->OnEvent(ftxui::Event::Character(' '));
  block->OnEvent(ftxui::Event::ArrowDown);
  block->OnEvent(ftxui::Event::ArrowDown);

  const std::string rendered = render();
  EXPECT_THAT(rendered, HasSubstr("  Chill mix [1]"));
  EXPECT_THAT(rendered, HasSubstr("♪   audio_player.cc"));

  // Without any song playing, icon is not shown anymore
  sidebar->OnCustomEvent(interface::CustomEvent::ClearSongInfo());
  EXPECT_THAT(render(), Not(HasSubstr("♪")));

  block->OnEvent(ftxui::Event::F1);
  EXPECT_THAT(render(), Not(HasSubstr("♪")));
}

/* ********************************************************************************************** */

TEST_F(SidebarTest, FollowSongPlayingUntilUserMovesAway) {
  auto sidebar = std::static_pointer_cast<interface::Sidebar>(block);
  auto play = [&](const std::string& filename) {
    sidebar->OnCustomEvent(interface::CustomEvent::UpdateSongInfo(
        model::Song{.filepath = LISTDIR_PATH + std::string("/") + filename}));
  };

  // While user does not move it, selected entry follows the song playing
  play("audio_player.cc");
  EXPECT_EQ(GetActiveFilename(), "audio_player.cc");

  play("block_file_info.cc");
  EXPECT_EQ(GetActiveFilename(), "block_file_info.cc");

  // After user moves it (e.g. to pick the next song), it is kept there
  block->OnEvent(ftxui::Event::ArrowDown);
  EXPECT_EQ(GetActiveFilename(), "block_main_content.cc");

  play("block_media_player.cc");
  EXPECT_EQ(GetActiveFilename(), "block_main_content.cc");
  EXPECT_EQ(GetCurrentPlaying().filename(), "block_media_player.cc");
  EXPECT_TRUE(IsFileHighlighted());

  // Until user plays something, then it follows the song playing again
  block->OnEvent(ftxui::Event::Return);
  play("block_main_content.cc");
  play("block_sidebar.cc");
  EXPECT_EQ(GetActiveFilename(), "block_sidebar.cc");
}

/* ********************************************************************************************** */

TEST_F(SidebarTest, KeepSearchWhenSongPlayingChanges) {
  auto render = [this]() {
    screen->Clear();
    ftxui::Render(*screen, block->Render());
    return utils::FilterAnsiCommands(screen->ToString());
  };

  // User is searching for something while a song is playing
  utils::QueueCharacterEvents(*block, "/player");
  EXPECT_THAT(render(), HasSubstr("Search:player"));

  // Next song starts, but search is not interrupted
  auto sidebar = std::static_pointer_cast<interface::Sidebar>(block);
  sidebar->OnCustomEvent(interface::CustomEvent::UpdateSongInfo(
      model::Song{.filepath = LISTDIR_PATH + std::string("/block_sidebar.cc")}));

  EXPECT_THAT(render(), HasSubstr("Search:player"));
  EXPECT_TRUE(IsFileHighlighted());
}

/* ********************************************************************************************** */

TEST_F(SidebarTest, KeepPlaylistSelectedWhenUserMovedAway) {
  std::filesystem::path file{LISTDIR_PATH + std::string("/audio_player.cc")};
  model::Playlists data{{
      model::Playlist{.index = 0, .name = "Chill mix", .songs = {model::Song{.filepath = file}}},
      model::Playlist{.index = 1, .name = "Lofi", .songs = {model::Song{.filepath = file}}},
  }};

  EXPECT_CALL(*file_handler_mock_, ParsePlaylists(_))
      .WillRepeatedly(DoAll(SetArgReferee<0>(data), Return(true)));
  EXPECT_CALL(*file_handler_mock_, SavePlaylists(_)).WillRepeatedly(Return(true));

  auto render = [this]() {
    screen->Clear();
    ftxui::Render(*screen, block->Render());
    return utils::FilterAnsiCommands(screen->ToString());
  };

  // Load playlists and select the second one
  block->OnEvent(ftxui::Event::F2);
  block->OnEvent(ftxui::Event::ArrowDown);
  EXPECT_EQ(GetSelectedPlaylistEntry(), 1);

  // Song from first playlist starts: it is highlighted, but its songs are not shown (otherwise
  // entry selected by user would move down) and selection is kept
  auto sidebar = std::static_pointer_cast<interface::Sidebar>(block);
  sidebar->OnCustomEvent(interface::CustomEvent::UpdateSongInfo(
      model::Song{.index = 0, .filepath = file, .playlist = "Chill mix"}));

  EXPECT_TRUE(IsPlaylistSongHighlighted());
  EXPECT_EQ(GetSelectedPlaylistEntry(), 1);
  EXPECT_THAT(render(), HasSubstr("▶ Lofi [1]"));
  EXPECT_THAT(render(), Not(HasSubstr("audio_player.cc")));
}

/* ********************************************************************************************** */

TEST_F(SidebarTest, EnterSearchModeAndNotifyFileSelection) {
  // Setup expectation for event disabling global mode
  EXPECT_CALL(*dispatcher, SendEvent(Field(&interface::CustomEvent::id,
                                           interface::CustomEvent::Identifier::DisableGlobalEvent)))
      .Times(1);

  // Setup expectation for file selection
  std::filesystem::path file{LISTDIR_PATH + std::string("/audio_player.cc")};
  EXPECT_CALL(*dispatcher,
              SendEvent(AllOf(
                  Field(&interface::CustomEvent::id,
                        interface::CustomEvent::Identifier::NotifyPlaylistSelection),
                  Field(&interface::CustomEvent::content,
                        VariantWith<model::Playlist>(IsQueueOf(Filenames{"audio_player.cc"}))))))
      .WillOnce(Invoke([&](const interface::CustomEvent&) {
        // As we don't have an instance of Terminal, process custom event directly
        auto derived = GetListDirectory();

        // Send event simulating the audio thread notifying that is playing a new song
        auto update_song = interface::CustomEvent::UpdateSongInfo(model::Song{.filepath = file});
        derived->OnCustomEvent(update_song);
      }));

  std::string typed{"/player"};
  utils::QueueCharacterEvents(*block, typed);

  // Setup expectation for event enabling global mode again
  EXPECT_CALL(*dispatcher, SendEvent(Field(&interface::CustomEvent::id,
                                           interface::CustomEvent::Identifier::EnableGlobalEvent)))
      .Times(1);
  block->OnEvent(ftxui::Event::Return);

  ftxui::Render(*screen, block->Render());

  std::string rendered = utils::FilterAnsiCommands(screen->ToString());

  std::string expected = R"(
╭ F1:files  F2:playlist ─────────────╮
│test                                │
│  ..                                │
│  audio_lyric_finder.cc             │
│▶ audio_player.cc                   │
│  block_file_info.cc                │
│  block_main_content.cc             │
│  block_media_player.cc             │
│  block_sidebar.cc                  │
│  CMakeLists.txt                    │
│  dialog_playlist.cc                │
│  driver_ffmpeg.cc                  │
│  driver_fftw.cc                    │
│  driver_ytdlp.cc                   │
│  general/                          │
╰────────────────────────────────────╯)";

  EXPECT_THAT(rendered, StrEq(expected));

  // Setup expectation for event disabling global mode
  EXPECT_CALL(*dispatcher, SendEvent(Field(&interface::CustomEvent::id,
                                           interface::CustomEvent::Identifier::DisableGlobalEvent)))
      .Times(1);

  typed = "/..";
  utils::QueueCharacterEvents(*block, typed);

  // Setup expectation for event enabling global mode again
  EXPECT_CALL(*dispatcher, SendEvent(Field(&interface::CustomEvent::id,
                                           interface::CustomEvent::Identifier::EnableGlobalEvent)))
      .Times(1);
  block->OnEvent(ftxui::Event::Return);

  // Clear screen and check for new render state
  screen->Clear();

  ftxui::Render(*screen, block->Render());

  rendered = utils::FilterAnsiCommands(screen->ToString());

  expected = R"(
╭ F1:files  F2:playlist ─────────────╮
│spectrum                            │)";

  // Instead of checking for the whole list, just check that changed the base directory
  EXPECT_THAT(rendered, HasSubstr(expected));

  // And that the directory we came from is selected
  EXPECT_THAT(rendered, HasSubstr("│▶ test/ "));
}

/* ********************************************************************************************** */

TEST_F(SidebarTest, SelectPreviousDirectoryAfterGoingUp) {
  // Enter "general" directory (found by search), then go back to parent directory using ".."
  std::string typed{"/general"};
  utils::QueueCharacterEvents(*block, typed);

  block->OnEvent(ftxui::Event::Return);
  EXPECT_EQ(GetCurrentDir().filename(), "general");

  block->OnEvent(ftxui::Event::Home);
  block->OnEvent(ftxui::Event::Return);
  EXPECT_EQ(GetCurrentDir().filename(), "test");

  // Cursor must be on the directory we came from, instead of ".."
  EXPECT_EQ(GetActiveFilename(), "general");

  ftxui::Render(*screen, block->Render());
  std::string rendered = utils::FilterAnsiCommands(screen->ToString());

  EXPECT_THAT(rendered, HasSubstr("│▶ general/ "));
}

/* ********************************************************************************************** */

TEST_F(SidebarTest, ReloadDirectoryOnFocus) {
  // Create temporary directory with a few files
  auto dir = std::filesystem::temp_directory_path() / "spectrum_test_reload_on_focus";
  std::filesystem::remove_all(dir);
  std::filesystem::create_directory(dir);
  utils::CreateEmptyFile(dir / "a.mp3");
  utils::CreateEmptyFile(dir / "c.mp3");

  EXPECT_CALL(*file_handler_mock_, ParsePlaylists(_)).WillOnce(Return(false));
  block = ftxui::Make<interface::Sidebar>(dispatcher, dir.string(), file_handler_mock_);

  auto sidebar = std::static_pointer_cast<interface::Block>(block);
  sidebar->SetFocused(true);

  // Select "c.mp3" and remove focus from block
  block->OnEvent(ftxui::Event::End);
  sidebar->SetFocused(false);

  // Add a new file while block is not focused, list must not change
  utils::CreateEmptyFile(dir / "b.mp3");

  ftxui::Render(*screen, block->Render());
  std::string rendered = utils::FilterAnsiCommands(screen->ToString());
  EXPECT_THAT(rendered, Not(HasSubstr("b.mp3")));

  // After getting focus again, list must contain the new file and keep "c.mp3" selected
  sidebar->SetFocused(true);

  screen->Clear();
  ftxui::Render(*screen, block->Render());
  rendered = utils::FilterAnsiCommands(screen->ToString());

  EXPECT_THAT(rendered, HasSubstr("│  b.mp3 "));
  EXPECT_THAT(rendered, HasSubstr("│▶ c.mp3 "));

  std::filesystem::remove_all(dir);
}

/* ********************************************************************************************** */

TEST_F(SidebarTest, DimNonAudioFiles) {
  // Create temporary directory with audio and non-audio files
  auto dir = std::filesystem::temp_directory_path() / "spectrum_test_dim_non_audio";
  std::filesystem::remove_all(dir);
  std::filesystem::create_directory(dir);
  utils::CreateEmptyFile(dir / "notes.txt");
  utils::CreateEmptyFile(dir / "song.FLAC");

  EXPECT_CALL(*file_handler_mock_, ParsePlaylists(_)).WillOnce(Return(false));
  block = ftxui::Make<interface::Sidebar>(dispatcher, dir.string(), file_handler_mock_);

  ftxui::Render(*screen, block->Render());

  // Check if first character from the given entry name is rendered as dimmed
  auto is_dimmed = [this](const std::string& name) {
    const int length = static_cast<int>(name.size());

    for (int y = 0; y < screen->dimy(); ++y) {
      for (int x = 0; x + length <= screen->dimx(); ++x) {
        bool match = true;
        for (int i = 0; i < length && match; ++i) {
          match = screen->PixelAt(x + i, y).character == name.substr(i, 1);
        }

        if (match) {
          return screen->PixelAt(x, y).dim;
        }
      }
    }

    ADD_FAILURE() << "Could not find entry " << name;
    return false;
  };

  EXPECT_TRUE(is_dimmed("notes.txt"));
  EXPECT_FALSE(is_dimmed("song.FLAC"));

  std::filesystem::remove_all(dir);
}

/* ********************************************************************************************** */

TEST_F(SidebarTest, NotifyFileSelection) {
  // Setup expectation for event sending
  std::filesystem::path file{"audio_player.cc"};
  EXPECT_CALL(*dispatcher,
              SendEvent(AllOf(Field(&interface::CustomEvent::id,
                                    interface::CustomEvent::Identifier::NotifyPlaylistSelection),
                              Field(&interface::CustomEvent::content,
                                    VariantWith<model::Playlist>(IsQueueOf(Filenames{file}))))))
      .Times(1);

  block->OnEvent(ftxui::Event::ArrowDown);
  block->OnEvent(ftxui::Event::ArrowDown);
  block->OnEvent(ftxui::Event::Return);

  ftxui::Render(*screen, block->Render());

  std::string rendered = utils::FilterAnsiCommands(screen->ToString());

  std::string expected = R"(
╭ F1:files  F2:playlist ─────────────╮
│test                                │
│  ..                                │
│  audio_lyric_finder.cc             │
│▶ audio_player.cc                   │
│  block_file_info.cc                │
│  block_main_content.cc             │
│  block_media_player.cc             │
│  block_sidebar.cc                  │
│  CMakeLists.txt                    │
│  dialog_playlist.cc                │
│  driver_ffmpeg.cc                  │
│  driver_fftw.cc                    │
│  driver_ytdlp.cc                   │
│  general/                          │
╰────────────────────────────────────╯)";

  EXPECT_THAT(rendered, StrEq(expected));
}

/* ********************************************************************************************** */

TEST_F(SidebarTest, NotifyFileSelectionWithQueueOfMediaFiles) {
  // Directory with media files, a file that is not media and a directory with a media extension
  auto dir = std::filesystem::temp_directory_path() / "spectrum_queue_test";
  std::filesystem::remove_all(dir);
  std::filesystem::create_directories(dir / "d.mp3");
  for (const auto& name : {"a.mp3", "b.flac", "c.txt", "e.ogg"}) std::ofstream(dir / name).put('x');

  EXPECT_CALL(*file_handler_mock_, ParsePlaylists(_)).WillOnce(Return(true));
  block = ftxui::Make<interface::Sidebar>(dispatcher, dir.string(), file_handler_mock_);
  std::static_pointer_cast<interface::Block>(block)->SetFocused(true);

  // Queue starts from selected file, then every other media file from list (wrapping around)
  EXPECT_CALL(
      *dispatcher,
      SendEvent(AllOf(
          Field(&interface::CustomEvent::id,
                interface::CustomEvent::Identifier::NotifyPlaylistSelection),
          Field(&interface::CustomEvent::content,
                VariantWith<model::Playlist>(IsQueueOf(Filenames{"b.flac", "e.ogg", "a.mp3"}))))));

  // Entries: "..", "a.mp3", "b.flac", "c.txt", "d.mp3" (directory), "e.ogg"
  for (int i = 0; i < 2; ++i) block->OnEvent(ftxui::Event::ArrowDown);
  block->OnEvent(ftxui::Event::Return);

  std::filesystem::remove_all(dir);
}

/* ********************************************************************************************** */

TEST_F(SidebarTest, RunTextAnimation) {
  // Hacky method to add new entry
  EmplaceFile(std::filesystem::path{"this_is_a_really_long_pathname_to_test.mp3"});

  // Setup expectation for event sending (to refresh UI)
  // p.s.: Times(5) is based on refresh timing from thread animation
  EXPECT_CALL(*dispatcher, SendEvent(Field(&interface::CustomEvent::id,
                                           interface::CustomEvent::Identifier::Refresh)))
      .Times(5);

  block->OnEvent(ftxui::Event::End);

  ftxui::Render(*screen, block->Render());

  std::string rendered = utils::FilterAnsiCommands(screen->ToString());

  std::string expected = R"(
╭ F1:files  F2:playlist ─────────────╮
│test                                │
│  block_sidebar.cc                  │
│  CMakeLists.txt                    │
│  dialog_playlist.cc                │
│  driver_ffmpeg.cc                  │
│  driver_fftw.cc                    │
│  driver_ytdlp.cc                   │
│  general/                          │
│  middleware_media_controller.cc    │
│  mock/                             │
│  util_argparser.cc                 │
│  util_file_handler.cc              │
│  web_musicbrainz.cc                │
│▶ this_is_a_really_long_pathname_to_│
╰────────────────────────────────────╯)";

  EXPECT_THAT(rendered, StrEq(expected));

  // Wait for a few moments to render again and see that text has changed
  screen->Clear();

  using namespace std::chrono_literals;
  std::this_thread::sleep_for(1.1s);

  ftxui::Render(*screen, block->Render());

  rendered = utils::FilterAnsiCommands(screen->ToString());

  expected = R"(
╭ F1:files  F2:playlist ─────────────╮
│test                                │
│  block_sidebar.cc                  │
│  CMakeLists.txt                    │
│  dialog_playlist.cc                │
│  driver_ffmpeg.cc                  │
│  driver_fftw.cc                    │
│  driver_ytdlp.cc                   │
│  general/                          │
│  middleware_media_controller.cc    │
│  mock/                             │
│  util_argparser.cc                 │
│  util_file_handler.cc              │
│  web_musicbrainz.cc                │
│▶ is_a_really_long_pathname_to_test.│
╰────────────────────────────────────╯)";

  EXPECT_THAT(rendered, StrEq(expected));
}

/* ********************************************************************************************** */

TEST_F(SidebarTest, KeepSuffixFromDirectoryWithLongName) {
  auto dir = std::filesystem::temp_directory_path() / "spectrum_test_directory_suffix";
  std::filesystem::remove_all(dir);
  std::filesystem::create_directories(dir / "a_really_long_directory_name_to_cut_here");

  // Hacky method to add new entries (a file with the same name is not a directory)
  EmplaceFile(dir / "a_really_long_directory_name_to_cut_here");
  EmplaceFile(std::filesystem::path{"a_really_long_directory_name_to_cut_here.mp3"});
  EmplaceFile(std::filesystem::path{"last.mp3"});

  // Parent directory is the only one without it
  ftxui::Render(*screen, block->Render());
  std::string rendered = utils::FilterAnsiCommands(screen->ToString());

  EXPECT_THAT(rendered, HasSubstr("│▶ ..  "));
  EXPECT_THAT(rendered, HasSubstr("│  general/  "));

  // Go to the last entry, to show the new ones
  block->OnEvent(ftxui::Event::End);

  screen->Clear();
  ftxui::Render(*screen, block->Render());
  rendered = utils::FilterAnsiCommands(screen->ToString());

  // Name is cut to fit, but not what tells that it is a directory
  EXPECT_THAT(rendered, HasSubstr("│  a_really_long_directory_name_to_…/│"));
  EXPECT_THAT(rendered, HasSubstr("│  a_really_long_directory_name_to_c…│"));
  EXPECT_THAT(rendered, HasSubstr("│▶ last.mp3  "));

  std::filesystem::remove_all(dir);
}

/* ********************************************************************************************** */

TEST_F(SidebarTest, TryToNavigateOnEmptySearch) {
  // Setup expectation for event disabling global mode
  EXPECT_CALL(*dispatcher, SendEvent(Field(&interface::CustomEvent::id,
                                           interface::CustomEvent::Identifier::DisableGlobalEvent)))
      .Times(1);

  std::string typed{"/notsomethingthatexists"};
  utils::QueueCharacterEvents(*block, typed);

  block->OnEvent(ftxui::Event::ArrowDown);
  block->OnEvent(ftxui::Event::ArrowDown);
  block->OnEvent(ftxui::Event::Return);

  ftxui::Render(*screen, block->Render());

  std::string rendered = utils::FilterAnsiCommands(screen->ToString());

  std::string expected = R"(
╭ F1:files  F2:playlist ─────────────╮
│test                                │
│  No matches                        │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│Search:notsomethingthatexists       │
╰────────────────────────────────────╯)";

  EXPECT_THAT(rendered, StrEq(expected));
}

/* ********************************************************************************************** */

TEST_F(SidebarTest, NavigateAndEraseCharactersOnSearch) {
  // Setup expectation for event disabling global mode
  EXPECT_CALL(*dispatcher, SendEvent(Field(&interface::CustomEvent::id,
                                           interface::CustomEvent::Identifier::DisableGlobalEvent)))
      .Times(1);

  std::string typed{"/block"};
  utils::QueueCharacterEvents(*block, typed);

  block->OnEvent(ftxui::Event::ArrowLeft);
  block->OnEvent(ftxui::Event::ArrowLeft);
  block->OnEvent(ftxui::Event::ArrowLeft);
  block->OnEvent(ftxui::Event::ArrowLeft);
  block->OnEvent(ftxui::Event::Backspace);

  block->OnEvent(ftxui::Event::ArrowRight);
  block->OnEvent(ftxui::Event::ArrowRight);
  block->OnEvent(ftxui::Event::Backspace);

  ftxui::Render(*screen, block->Render());

  std::string rendered = utils::FilterAnsiCommands(screen->ToString());

  std::string expected = R"(
╭ F1:files  F2:playlist ─────────────╮
│test                                │
│  No matches                        │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│Search:lck                          │
╰────────────────────────────────────╯)";

  EXPECT_THAT(rendered, StrEq(expected));
}

/* ********************************************************************************************** */

TEST_F(SidebarTest, ScrollMenuOnBigList) {
  // Hacky method to add new entries until it fills the screen
  for (int i = 0; i < 5; i++) {
    EmplaceFile(std::filesystem::path{"some_music_" + std::to_string(i) + ".mp3"});
  }

  // Navigate to the end and check if list moves on the screen according to selected entry
  block->OnEvent(ftxui::Event::End);
  ftxui::Render(*screen, block->Render());

  std::string rendered = utils::FilterAnsiCommands(screen->ToString());

  std::string expected = R"(
╭ F1:files  F2:playlist ─────────────╮
│test                                │
│  driver_fftw.cc                    │
│  driver_ytdlp.cc                   │
│  general/                          │
│  middleware_media_controller.cc    │
│  mock/                             │
│  util_argparser.cc                 │
│  util_file_handler.cc              │
│  web_musicbrainz.cc                │
│  some_music_0.mp3                  │
│  some_music_1.mp3                  │
│  some_music_2.mp3                  │
│  some_music_3.mp3                  │
│▶ some_music_4.mp3                  │
╰────────────────────────────────────╯)";

  EXPECT_THAT(rendered, StrEq(expected));
}

/* ********************************************************************************************** */

/**
 * @brief Tests with Sidebar class using a callback to check if file contains audio stream
 */
class SidebarAudioCheckTest : public ::SidebarTest {
 protected:
  void SetUp() override {
    screen = std::make_unique<ftxui::Screen>(38, 15);
    dispatcher = std::make_shared<EventDispatcherMock>();

    EXPECT_CALL(*file_handler_mock_, ParsePlaylists(_)).WillOnce(Return(true));

    // Only these files are considered to contain an audio stream
    auto contains_audio = [](const util::File& file) {
      return file.filename() == "audio_player.cc" || file.filename() == "block_media_player.cc";
    };

    block = ftxui::Make<interface::Sidebar>(dispatcher, LISTDIR_PATH, file_handler_mock_,
                                            contains_audio);

    auto dummy = std::static_pointer_cast<interface::Block>(block);
    dummy->SetFocused(true);
  }
};

/* ********************************************************************************************** */

TEST_F(SidebarAudioCheckTest, SelectFileWithoutAudioStream) {
  // File without audio stream must not be sent to player (it would stop current song)
  EXPECT_CALL(*dispatcher, SendEvent(_)).Times(::testing::AnyNumber());
  EXPECT_CALL(*dispatcher,
              SendEvent(Field(&interface::CustomEvent::id,
                              interface::CustomEvent::Identifier::NotifyFileSelection)))
      .Times(0);

  EXPECT_CALL(*dispatcher,
              SetApplicationError(Eq(error::kFileNotSupported), StrEq("block_file_info.cc")));

  // Select "block_file_info.cc"
  block->OnEvent(ftxui::Event::ArrowDown);
  block->OnEvent(ftxui::Event::ArrowDown);
  block->OnEvent(ftxui::Event::ArrowDown);
  block->OnEvent(ftxui::Event::Return);
}

/* ********************************************************************************************** */

TEST_F(SidebarTest, MouseWheelOnMenus) {
  // Render block to calculate position of each element on screen
  ftxui::Render(*screen, block->Render());
  ftxui::Box box = GetFilesMenuBox();

  auto wheel = [](ftxui::Mouse::Button button, const ftxui::Box& box) {
    return ftxui::Event::Mouse("", ftxui::Mouse{.button = button,
                                                .motion = ftxui::Mouse::Pressed,
                                                .x = box.x_min + 1,
                                                .y = box.y_min + 1});
  };

  // Scroll down twice and up once on files list (starting from "..")
  EXPECT_TRUE(block->OnEvent(wheel(ftxui::Mouse::WheelDown, box)));
  EXPECT_TRUE(block->OnEvent(wheel(ftxui::Mouse::WheelDown, box)));
  EXPECT_TRUE(block->OnEvent(wheel(ftxui::Mouse::WheelUp, box)));

  EXPECT_THAT(GetActiveFilename(), Eq("audio_lyric_finder.cc"));

  // Scrolling on an empty list must not do anything
  model::Playlists data{};
  EXPECT_CALL(*file_handler_mock_, ParsePlaylists(_))
      .WillOnce(DoAll(SetArgReferee<0>(data), Return(true)));

  block->OnEvent(ftxui::Event::F2);
  screen->Clear();
  ftxui::Render(*screen, block->Render());

  box = GetPlaylistsMenuBox();
  block->OnEvent(wheel(ftxui::Mouse::WheelDown, box));
  block->OnEvent(wheel(ftxui::Mouse::WheelUp, box));

  EXPECT_FALSE(HasActivePlaylistEntry());
}

/* ********************************************************************************************** */

TEST_F(SidebarTest, MouseWheelOnEmptySpaceFromMenu) {
  //! Row without any entry, as there are only two playlists
  static constexpr int kEmptyRow = 5;

  const std::filesystem::path file{"/tmp/song.mp3"};

  model::Playlists data{{
      model::Playlist{.index = 0, .name = "Chill mix", .songs = {model::Song{.filepath = file}}},
      model::Playlist{.index = 1, .name = "Lofi", .songs = {model::Song{.filepath = file}}},
  }};

  EXPECT_CALL(*file_handler_mock_, ParsePlaylists(_))
      .WillRepeatedly(DoAll(SetArgReferee<0>(data), Return(true)));

  block->OnEvent(ftxui::Event::F2);
  ftxui::Render(*screen, block->Render());

  ftxui::Box box = GetPlaylistsMenuBox();

  auto wheel = [&box](ftxui::Mouse::Button button, int row) {
    return ftxui::Event::Mouse("", ftxui::Mouse{.button = button,
                                                .motion = ftxui::Mouse::Pressed,
                                                .x = box.x_min + 1,
                                                .y = box.y_min + row});
  };

  // Mouse wheel works anywhere on menu, and not only on rows with an entry
  ASSERT_EQ(GetSelectedPlaylistEntry(), 0);

  EXPECT_TRUE(block->OnEvent(wheel(ftxui::Mouse::WheelDown, kEmptyRow)));
  EXPECT_EQ(GetSelectedPlaylistEntry(), 1);

  EXPECT_TRUE(block->OnEvent(wheel(ftxui::Mouse::WheelUp, kEmptyRow)));
  EXPECT_EQ(GetSelectedPlaylistEntry(), 0);

  // But not on buttons below it
  EXPECT_FALSE(block->OnEvent(wheel(ftxui::Mouse::WheelDown, box.y_max - box.y_min + 1)));
  EXPECT_EQ(GetSelectedPlaylistEntry(), 0);
}

/* ********************************************************************************************** */

TEST_F(SidebarTest, MouseOnMenusAsksForFocus) {
  using interface::CustomEvent;

  auto sidebar = std::static_pointer_cast<interface::Block>(block);

  auto focus_on_sidebar = [] {
    return AllOf(Field(&CustomEvent::id, CustomEvent::Identifier::SetFocused),
                 Field(&CustomEvent::content,
                       VariantWith<model::BlockIdentifier>(model::BlockIdentifier::Sidebar)));
  };

  //! Create mouse event on the second entry from menu
  auto mouse_at = [](const ftxui::Box& box, ftxui::Mouse::Button button,
                     ftxui::Mouse::Motion motion) {
    return ftxui::Event::Mouse(
        "",
        ftxui::Mouse{.button = button, .motion = motion, .x = box.x_min + 1, .y = box.y_min + 1});
  };

  // Simulate another block taking focus
  sidebar->SetFocused(false);
  ftxui::Render(*screen, block->Render());

  // Clicking on a file must play it and also ask for focus, so keys go to this list afterwards
  EXPECT_CALL(*dispatcher,
              SendEvent(Field(&CustomEvent::id, CustomEvent::Identifier::NotifyPlaylistSelection)));
  EXPECT_CALL(*dispatcher, SendEvent(focus_on_sidebar()));

  EXPECT_TRUE(block->OnEvent(
      mouse_at(GetFilesMenuBox(), ftxui::Mouse::Left, ftxui::Mouse::Released)));
  EXPECT_THAT(GetActiveFilename(), Eq("audio_lyric_finder.cc"));

  testing::Mock::VerifyAndClearExpectations(dispatcher.get());

  // Show playlists (as block is focused while doing it, there is nothing to ask for)
  const std::filesystem::path file{"/tmp/song.mp3"};

  model::Playlists data{{
      model::Playlist{.index = 0, .name = "Chill mix", .songs = {model::Song{.filepath = file}}},
      model::Playlist{.index = 1, .name = "Lofi", .songs = {model::Song{.filepath = file}}},
  }};

  EXPECT_CALL(*file_handler_mock_, ParsePlaylists(_))
      .WillRepeatedly(DoAll(SetArgReferee<0>(data), Return(true)));

  sidebar->SetFocused(true);
  block->OnEvent(ftxui::Event::F2);

  // And again, another block takes focus
  sidebar->SetFocused(false);
  screen->Clear();
  ftxui::Render(*screen, block->Render());

  // Same for mouse wheel on playlists
  EXPECT_CALL(*dispatcher, SendEvent(focus_on_sidebar()));

  EXPECT_TRUE(block->OnEvent(
      mouse_at(GetPlaylistsMenuBox(), ftxui::Mouse::WheelDown, ftxui::Mouse::Pressed)));
  EXPECT_EQ(GetSelectedPlaylistEntry(), 1);
}

/* ********************************************************************************************** */

TEST_F(SidebarTest, EmptyPlaylist) {
  model::Playlists data{};

  EXPECT_CALL(*file_handler_mock_, ParsePlaylists(_))
      .WillOnce(DoAll(SetArgReferee<0>(data), Return(true)));

  block->OnEvent(ftxui::Event::F2);

  ftxui::Render(*screen, block->Render());

  std::string rendered = utils::FilterAnsiCommands(screen->ToString());

  std::string expected = R"(
╭ F1:files  F2:playlist ─────────────╮
│  No playlists, press c to create   │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│   c create · o modify · d delete   │
╰────────────────────────────────────╯)";

  EXPECT_THAT(rendered, StrEq(expected));
}

/* ********************************************************************************************** */

TEST_F(SidebarTest, SinglePlaylist) {
  model::Playlists data{{
      model::Playlist{
          .index = 0,
          .name = "Chill mix",
          .songs = {model::Song{.filepath = "chilling 1.mp3"},
                    model::Song{.filepath = "chilling 2.mp3"},
                    model::Song{.filepath = "chilling 2.mp3"}},
      },
  }};

  EXPECT_CALL(*file_handler_mock_, ParsePlaylists(_))
      .WillOnce(DoAll(SetArgReferee<0>(data), Return(true)));

  block->OnEvent(ftxui::Event::F2);

  ftxui::Render(*screen, block->Render());

  std::string rendered = utils::FilterAnsiCommands(screen->ToString());

  std::string expected = R"(
╭ F1:files  F2:playlist ─────────────╮
│▶ Chill mix [3]                     │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│   c create · o modify · d delete   │
╰────────────────────────────────────╯)";

  EXPECT_THAT(rendered, StrEq(expected));
}

/* ********************************************************************************************** */

TEST_F(SidebarTest, NavigateOnPlaylist) {
  model::Playlists data{{
      model::Playlist{
          .index = 0,
          .name = "Chill mix",
          .songs =
              {
                  model::Song{.filepath = "chilling 1.mp3"},
                  model::Song{.filepath = "chilling 2.mp3"},
                  model::Song{.filepath = "chilling 3.mp3"},
              },
      },
      model::Playlist{
          .index = 1,
          .name = "Lofi",
          .songs =
              {
                  model::Song{.filepath = "lofi 1.mp3"},
                  model::Song{.filepath = "lofi 2.mp3"},
                  model::Song{.filepath = "lofi 2.mp3"},
              },
      },
  }};

  EXPECT_CALL(*file_handler_mock_, ParsePlaylists(_))
      .WillOnce(DoAll(SetArgReferee<0>(data), Return(true)));

  block->OnEvent(ftxui::Event::F2);

  ftxui::Render(*screen, block->Render());

  std::string rendered = utils::FilterAnsiCommands(screen->ToString());

  std::string expected = R"(
╭ F1:files  F2:playlist ─────────────╮
│▶ Chill mix [3]                     │
│  Lofi [3]                          │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│   c create · o modify · d delete   │
╰────────────────────────────────────╯)";

  EXPECT_THAT(rendered, StrEq(expected));

  // Open first playlist and select last song
  std::string typed{"ljjj"};
  utils::QueueCharacterEvents(*block, typed);

  // Clear screen and check for new render state
  screen->Clear();

  ftxui::Render(*screen, block->Render());

  rendered = utils::FilterAnsiCommands(screen->ToString());

  expected = R"(
╭ F1:files  F2:playlist ─────────────╮
│  Chill mix [3]                     │
│    chilling 1.mp3                  │
│    chilling 2.mp3                  │
│▶   chilling 3.mp3                  │
│  Lofi [3]                          │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│   c create · o modify · d delete   │
╰────────────────────────────────────╯)";

  EXPECT_THAT(rendered, StrEq(expected));

  // Now close first playlist, open the second one and select second song
  block->OnEvent(ftxui::Event::Home);

  typed = "hjljj";
  utils::QueueCharacterEvents(*block, typed);

  // Clear screen and check for new render state
  screen->Clear();

  ftxui::Render(*screen, block->Render());

  rendered = utils::FilterAnsiCommands(screen->ToString());

  expected = R"(
╭ F1:files  F2:playlist ─────────────╮
│  Chill mix [3]                     │
│  Lofi [3]                          │
│    lofi 1.mp3                      │
│▶   lofi 2.mp3                      │
│    lofi 2.mp3                      │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│   c create · o modify · d delete   │
╰────────────────────────────────────╯)";

  EXPECT_THAT(rendered, StrEq(expected));
}

/* ********************************************************************************************** */

TEST_F(SidebarTest, SearchOnPlaylistAndNotify) {
  model::Playlists data{{
      model::Playlist{
          .index = 0,
          .name = "Chill mix",
          .songs =
              {
                  model::Song{.filepath = "chilling 1.mp3"},
                  model::Song{.filepath = "chilling 2.mp3"},
                  model::Song{.filepath = "chilling 3.mp3"},
              },
      },
      model::Playlist{
          .index = 1,
          .name = "Lofi",
          .songs =
              {
                  model::Song{.filepath = "lofi 1.mp3"},
                  model::Song{.filepath = "lofi 2.mp3"},
                  model::Song{.filepath = "lofi 3.mp3"},
              },
      },
  }};

  EXPECT_CALL(*file_handler_mock_, ParsePlaylists(_))
      .WillOnce(DoAll(SetArgReferee<0>(data), Return(true)));

  block->OnEvent(ftxui::Event::F2);

  // Setup expectation for event disabling global mode
  EXPECT_CALL(*dispatcher, SendEvent(Field(&interface::CustomEvent::id,
                                           interface::CustomEvent::Identifier::DisableGlobalEvent)))
      .Times(1);

  // Enable search and look for a lofi song
  std::string typed{"/lofi 2"};
  utils::QueueCharacterEvents(*block, typed);

  // Select song itself
  block->OnEvent(ftxui::Event::ArrowDown);

  ftxui::Render(*screen, block->Render());

  std::string rendered = utils::FilterAnsiCommands(screen->ToString());

  std::string expected = R"(
╭ F1:files  F2:playlist ─────────────╮
│  Lofi [1]                          │
│▶   lofi 2.mp3                      │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│Search:lofi 2                       │
│                                    │
│   c create · o modify · d delete   │
╰────────────────────────────────────╯)";

  EXPECT_THAT(rendered, StrEq(expected));

  // Setup expectation for event enabling global mode again
  EXPECT_CALL(*dispatcher, SendEvent(Field(&interface::CustomEvent::id,
                                           interface::CustomEvent::Identifier::EnableGlobalEvent)))
      .Times(1);

  // Setup expectation for playlist sent by element (should be shuffled based on selected entry)
  model::Playlist playlist{
      .index = 1,
      .name = "Lofi",
      .songs =
          {
              model::Song{.filepath = "lofi 2.mp3"},
              model::Song{.filepath = "lofi 3.mp3"},
              model::Song{.filepath = "lofi 1.mp3"},
          },
  };

  EXPECT_CALL(*dispatcher,
              SendEvent(AllOf(Field(&interface::CustomEvent::id,
                                    interface::CustomEvent::Identifier::NotifyPlaylistSelection),
                              Field(&interface::CustomEvent::content,
                                    VariantWith<model::Playlist>(playlist)))));

  // Execute action on selected entry
  block->OnEvent(ftxui::Event::Return);
}

/* ********************************************************************************************** */

TEST_F(SidebarTest, SaveAllPlaylistsWhileSearching) {
  model::Playlists data{{
      model::Playlist{
          .index = 0,
          .name = "Chill mix",
          .songs = {model::Song{.filepath = "chilling 1.mp3"},
                    model::Song{.filepath = "chilling 2.mp3"}},
      },
      model::Playlist{
          .index = 1,
          .name = "Lofi",
          .songs = {model::Song{.filepath = "lofi 1.mp3"}, model::Song{.filepath = "lofi 2.mp3"}},
      },
  }};

  EXPECT_CALL(*file_handler_mock_, ParsePlaylists(_))
      .WillOnce(DoAll(SetArgReferee<0>(data), Return(true)));
  EXPECT_CALL(*dispatcher, SendEvent(_)).Times(AnyNumber());

  block->OnEvent(ftxui::Event::F2);

  // Search shows only a single song from a single playlist
  std::string typed{"/lofi 2"};
  utils::QueueCharacterEvents(*block, typed);

  // But playlists are saved with all their songs when a song starts playing
  model::Playlists saved;
  EXPECT_CALL(*file_handler_mock_, SavePlaylists(_))
      .WillOnce(DoAll(SaveArg<0>(&saved), Return(true)));

  auto sidebar = std::static_pointer_cast<interface::Sidebar>(block);
  sidebar->OnCustomEvent(interface::CustomEvent::UpdateSongInfo(
      model::Song{.index = 1, .filepath = "lofi 2.mp3", .playlist = "Lofi"}));

  // Song playing is also updated with its information, so only compare what identifies them
  auto files = [](const model::Playlists& playlists) {
    std::vector<std::string> result;
    for (const auto& playlist : playlists) {
      result.push_back(playlist.name);
      for (const auto& song : playlist.songs) result.push_back(song.filepath.string());
    }
    return result;
  };

  EXPECT_EQ(files(saved), files(data));
}

/* ********************************************************************************************** */

TEST_F(SidebarTest, NotifyLastPlaylist) {
  model::Playlists data{{
      model::Playlist{
          .index = 0,
          .name = "Chill mix",
          .songs =
              {
                  model::Song{.filepath = "chilling 1.mp3"},
                  model::Song{.filepath = "chilling 2.mp3"},
                  model::Song{.filepath = "chilling 3.mp3"},
              },
      },
      model::Playlist{
          .index = 1,
          .name = "Lofi",
          .songs =
              {
                  model::Song{.filepath = "lofi 1.mp3"},
                  model::Song{.filepath = "lofi 2.mp3"},
                  model::Song{.filepath = "lofi 3.mp3"},
              },
      },
      model::Playlist{
          .index = 2,
          .name = "Electro",
          .songs =
              {
                  model::Song{.filepath = "electro 1.mp3"},
                  model::Song{.filepath = "electro 2.mp3"},
              },
      },
  }};

  EXPECT_CALL(*file_handler_mock_, ParsePlaylists(_))
      .WillOnce(DoAll(SetArgReferee<0>(data), Return(true)));

  block->OnEvent(ftxui::Event::F2);

  // Select last playlist and play
  std::string typed{"jj"};
  utils::QueueCharacterEvents(*block, typed);

  // Setup expectation for playlist sent by element
  model::Playlist playlist{
      .index = 2,
      .name = "Electro",
      .songs =
          {
              model::Song{.filepath = "electro 1.mp3"},
              model::Song{.filepath = "electro 2.mp3"},
          },
  };

  EXPECT_CALL(*dispatcher,
              SendEvent(AllOf(Field(&interface::CustomEvent::id,
                                    interface::CustomEvent::Identifier::NotifyPlaylistSelection),
                              Field(&interface::CustomEvent::content,
                                    VariantWith<model::Playlist>(playlist)))));

  // Execute action on selected entry
  block->OnEvent(ftxui::Event::Return);

  ftxui::Render(*screen, block->Render());

  std::string rendered = utils::FilterAnsiCommands(screen->ToString());

  std::string expected = R"(
╭ F1:files  F2:playlist ─────────────╮
│  Chill mix [3]                     │
│  Lofi [3]                          │
│▶ Electro [2]                       │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│   c create · o modify · d delete   │
╰────────────────────────────────────╯)";

  EXPECT_THAT(rendered, StrEq(expected));
}

/* ********************************************************************************************** */

TEST_F(SidebarTest, RunTextAnimationOnPlaylistName) {
  model::Playlists data{
      {model::Playlist{
           .index = 0,
           .name = "Chill mix really long and the coolest of them all",
           .songs =
               {
                   model::Song{.filepath = "chilling 1.mp3"},
                   model::Song{.filepath = "chilling 3.mp3"},
                   model::Song{.filepath = "chilling with a really long name.mp3"},
               },
       },
       model::Playlist{
           .index = 1,
           .name = "Lofi",
           .songs =
               {
                   model::Song{.filepath = "lofi 1.mp3"},
                   model::Song{.filepath = "lofi 2.mp3"},
                   model::Song{.filepath = "lofi 3.mp3"},
               },
       }}};

  EXPECT_CALL(*file_handler_mock_, ParsePlaylists(_))
      .WillOnce(DoAll(SetArgReferee<0>(data), Return(true)));

  block->OnEvent(ftxui::Event::F2);

  // Setup expectation for event sending (to refresh UI)
  // p.s.: Times(5) is based on refresh timing from thread animation
  EXPECT_CALL(*dispatcher, SendEvent(Field(&interface::CustomEvent::id,
                                           interface::CustomEvent::Identifier::Refresh)))
      .Times(5);

  // Select last song from the first playlist
  std::string typed{"l"};
  utils::QueueCharacterEvents(*block, typed);

  // Render element
  ftxui::Render(*screen, block->Render());

  std::string rendered = utils::FilterAnsiCommands(screen->ToString());

  std::string expected = R"(
╭ F1:files  F2:playlist ─────────────╮
│▶ Chill mix really long and the coo │
│    chilling 1.mp3                  │
│    chilling 3.mp3                  │
│    chilling with a really long na… │
│  Lofi [3]                          │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│   c create · o modify · d delete   │
╰────────────────────────────────────╯)";

  EXPECT_THAT(rendered, StrEq(expected));

  // Wait for a few moments to render again and see that text has changed
  screen->Clear();

  using namespace std::chrono_literals;
  std::this_thread::sleep_for(1.1s);

  ftxui::Render(*screen, block->Render());

  rendered = utils::FilterAnsiCommands(screen->ToString());

  expected = R"(
╭ F1:files  F2:playlist ─────────────╮
│▶  mix really long and the coolest  │
│    chilling 1.mp3                  │
│    chilling 3.mp3                  │
│    chilling with a really long na… │
│  Lofi [3]                          │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│   c create · o modify · d delete   │
╰────────────────────────────────────╯)";

  EXPECT_THAT(rendered, StrEq(expected));

  // Select first song and check that animation will stop
  typed = "j";
  utils::QueueCharacterEvents(*block, typed);

  // Redraw element on screen
  screen->Clear();
  ftxui::Render(*screen, block->Render());

  rendered = utils::FilterAnsiCommands(screen->ToString());

  expected = R"(
╭ F1:files  F2:playlist ─────────────╮
│  Chill mix really long and th… [3] │
│▶   chilling 1.mp3                  │
│    chilling 3.mp3                  │
│    chilling with a really long na… │
│  Lofi [3]                          │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│   c create · o modify · d delete   │
╰────────────────────────────────────╯)";

  EXPECT_THAT(rendered, StrEq(expected));
}

/* ********************************************************************************************** */

TEST_F(SidebarTest, RunTextAnimationOnPlaylistSong) {
  model::Playlists data{
      {model::Playlist{
           .index = 0,
           .name = "Chill mix",
           .songs =
               {
                   model::Song{.filepath = "chilling 1.mp3"},
                   model::Song{.filepath = "chilling 3.mp3"},
                   model::Song{.filepath = "chilling with a really long name.mp3"},
               },
       },
       model::Playlist{
           .index = 1,
           .name = "Lofi",
           .songs =
               {
                   model::Song{.filepath = "lofi 1.mp3"},
                   model::Song{.filepath = "lofi 2.mp3"},
                   model::Song{.filepath = "lofi 3.mp3"},
               },
       }}};

  EXPECT_CALL(*file_handler_mock_, ParsePlaylists(_))
      .WillOnce(DoAll(SetArgReferee<0>(data), Return(true)));

  block->OnEvent(ftxui::Event::F2);

  // Setup expectation for event sending (to refresh UI)
  // p.s.: Times(5) is based on refresh timing from thread animation
  EXPECT_CALL(*dispatcher, SendEvent(Field(&interface::CustomEvent::id,
                                           interface::CustomEvent::Identifier::Refresh)))
      .Times(5);

  // Select last song from the first playlist
  std::string typed{"ljjj"};
  utils::QueueCharacterEvents(*block, typed);

  // Render element
  ftxui::Render(*screen, block->Render());

  std::string rendered = utils::FilterAnsiCommands(screen->ToString());

  std::string expected = R"(
╭ F1:files  F2:playlist ─────────────╮
│  Chill mix [3]                     │
│    chilling 1.mp3                  │
│    chilling 3.mp3                  │
│▶   chilling with a really long nam │
│  Lofi [3]                          │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│   c create · o modify · d delete   │
╰────────────────────────────────────╯)";

  EXPECT_THAT(rendered, StrEq(expected));

  // Wait for a few moments to render again and see that text has changed
  screen->Clear();

  using namespace std::chrono_literals;
  std::this_thread::sleep_for(1.1s);

  ftxui::Render(*screen, block->Render());

  rendered = utils::FilterAnsiCommands(screen->ToString());

  expected = R"(
╭ F1:files  F2:playlist ─────────────╮
│  Chill mix [3]                     │
│    chilling 1.mp3                  │
│    chilling 3.mp3                  │
│▶   ing with a really long name.mp3 │
│  Lofi [3]                          │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│   c create · o modify · d delete   │
╰────────────────────────────────────╯)";

  EXPECT_THAT(rendered, StrEq(expected));

  // Open next playlist and check that animation will stop
  typed = "jl";
  utils::QueueCharacterEvents(*block, typed);

  // Redraw element on screen
  screen->Clear();
  ftxui::Render(*screen, block->Render());

  rendered = utils::FilterAnsiCommands(screen->ToString());

  expected = R"(
╭ F1:files  F2:playlist ─────────────╮
│  Chill mix [3]                     │
│    chilling 1.mp3                  │
│    chilling 3.mp3                  │
│    chilling with a really long na… │
│▶ Lofi [3]                          │
│    lofi 1.mp3                      │
│    lofi 2.mp3                      │
│    lofi 3.mp3                      │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│   c create · o modify · d delete   │
╰────────────────────────────────────╯)";

  EXPECT_THAT(rendered, StrEq(expected));
}

/* ********************************************************************************************** */

TEST_F(SidebarTest, ForceClickOnEmptyPlaylistWhileOnSearchMode) {
  model::Playlists data{{model::Playlist{
                             .index = 0,
                             .name = "Chill mix",
                             .songs =
                                 {
                                     model::Song{.filepath = "chilling 1.mp3"},
                                     model::Song{.filepath = "chilling 2.mp3"},
                                     model::Song{.filepath = "chilling 3.mp3"},
                                 },
                         },
                         model::Playlist{
                             .index = 1,
                             .name = "Lofi",
                             .songs = {},
                         }}};

  EXPECT_CALL(*file_handler_mock_, ParsePlaylists(_))
      .WillOnce(DoAll(SetArgReferee<0>(data), Return(true)));

  block->OnEvent(ftxui::Event::F2);

  // Setup expectation for event disabling global mode
  EXPECT_CALL(*dispatcher, SendEvent(Field(&interface::CustomEvent::id,
                                           interface::CustomEvent::Identifier::DisableGlobalEvent)))
      .Times(1);

  // Enter search mode and type some stuff
  std::string typed{"/lofi"};
  utils::QueueCharacterEvents(*block, typed);

  // Setup expectation for event enabling global mode again
  EXPECT_CALL(*dispatcher, SendEvent(Field(&interface::CustomEvent::id,
                                           interface::CustomEvent::Identifier::EnableGlobalEvent)))
      .Times(1);

  // Must not send a playlist notification as it will be empty (no songs at all)
  EXPECT_CALL(*dispatcher,
              SendEvent(Field(&interface::CustomEvent::id,
                              interface::CustomEvent::Identifier::NotifyPlaylistSelection)))
      .Times(0);

  // Execute action on selected entry
  block->OnEvent(ftxui::Event::Return);

  ftxui::Render(*screen, block->Render());

  std::string rendered = utils::FilterAnsiCommands(screen->ToString());

  std::string expected = R"(
╭ F1:files  F2:playlist ─────────────╮
│▶ Chill mix [3]                     │
│  Lofi [0]                          │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│   c create · o modify · d delete   │
╰────────────────────────────────────╯)";

  EXPECT_THAT(rendered, StrEq(expected));
}

/* ********************************************************************************************** */

TEST_F(SidebarTest, ShowPlaylistManagerWithKeybindings) {
  model::Playlists data{{model::Playlist{
                             .index = 0,
                             .name = "Chill mix",
                             .songs =
                                 {
                                     model::Song{.filepath = "chilling 1.mp3"},
                                     model::Song{.filepath = "chilling 2.mp3"},
                                     model::Song{.filepath = "chilling 3.mp3"},
                                 },
                         },
                         model::Playlist{
                             .index = 1,
                             .name = "Lofi",
                             .songs = {},
                         }}};

  EXPECT_CALL(*file_handler_mock_, ParsePlaylists(_))
      .WillOnce(DoAll(SetArgReferee<0>(data), Return(true)));

  block->OnEvent(ftxui::Event::F2);

  // Setup expectation for playlist operation
  model::PlaylistOperation expected_operation{
      .action = model::PlaylistOperation::Operation::Create,
      .playlist = model::Playlist{.index = 2},
      .other_names = {"Chill mix", "Lofi"},
  };

  EXPECT_CALL(*dispatcher,
              SendEvent(AllOf(Field(&interface::CustomEvent::id,
                                    interface::CustomEvent::Identifier::ShowPlaylistManager),
                              Field(&interface::CustomEvent::content,
                                    VariantWith<model::PlaylistOperation>(expected_operation)))));

  // Type keybind to show dialog for playlist creation
  std::string typed{"c"};
  utils::QueueCharacterEvents(*block, typed);

  expected_operation = {
      .action = model::PlaylistOperation::Operation::Modify,
      .playlist = data[0],
      .other_names = {"Lofi"},
  };

  // Setup expectation for playlist operation
  EXPECT_CALL(*dispatcher,
              SendEvent(AllOf(Field(&interface::CustomEvent::id,
                                    interface::CustomEvent::Identifier::ShowPlaylistManager),
                              Field(&interface::CustomEvent::content,
                                    VariantWith<model::PlaylistOperation>(expected_operation)))));

  // Type keybind to show dialog for playlist modification
  typed = "o";
  utils::QueueCharacterEvents(*block, typed);

  model::QuestionData expected_question{
      .question = std::string("Do you want to delete \"" + data[0].name + "\"?"),
  };

  // Setup expectation for playlist operation
  EXPECT_CALL(*dispatcher,
              SendEvent(AllOf(Field(&interface::CustomEvent::id,
                                    interface::CustomEvent::Identifier::ShowQuestionDialog),
                              Field(&interface::CustomEvent::content,
                                    VariantWith<model::QuestionData>(expected_question)))))
      .WillOnce(Invoke([](const interface::CustomEvent& event) {
        // Check that one of these callbacks (yes) are not null and callable
        const auto& question_content = event.GetContent<model::QuestionData>();
        EXPECT_TRUE(question_content.cb_yes);
        EXPECT_FALSE(question_content.cb_no);
      }));

  // Type keybind to show dialog for playlist modification
  typed = "d";
  utils::QueueCharacterEvents(*block, typed);
}

/* ********************************************************************************************** */

TEST_F(SidebarTest, SaveNewPlaylistIntoFile) {
  model::Playlists data{};

  EXPECT_CALL(*file_handler_mock_, ParsePlaylists(_))
      .WillOnce(DoAll(SetArgReferee<0>(data), Return(true)));

  block->OnEvent(ftxui::Event::F2);

  model::Playlist playlist{.index = 0,
                           .name = "JPop",
                           .songs = {
                               model::Song{.filepath = "some of the coolest jpop 1.mp3"},
                               model::Song{.filepath = "some of the coolest jpop 2.mp3"},
                               model::Song{.filepath = "some of the coolest jpop 3.mp3"},
                           }};

  interface::CustomEvent save_playlist = interface::CustomEvent::SavePlaylistsToFile(playlist);

  // Setup expectation for saving playlist
  model::Playlists expected_playlists{playlist};

  EXPECT_CALL(*file_handler_mock_, SavePlaylists(expected_playlists)).WillOnce(Return(true));

  // Process custom event directly (in real life, it would be the playlist dialog sending it)
  GetPlaylistViewer()->OnCustomEvent(save_playlist);

  // Open new playlist
  block->OnEvent(ftxui::Event::Character('l'));

  // Check for rendered screen
  ftxui::Render(*screen, block->Render());
  std::string rendered = utils::FilterAnsiCommands(screen->ToString());

  std::string expected = R"(
╭ F1:files  F2:playlist ─────────────╮
│▶ JPop [3]                          │
│    some of the coolest jpop 1.mp3  │
│    some of the coolest jpop 2.mp3  │
│    some of the coolest jpop 3.mp3  │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│   c create · o modify · d delete   │
╰────────────────────────────────────╯)";

  EXPECT_THAT(rendered, StrEq(expected));
}

/* ********************************************************************************************** */

TEST_F(SidebarTest, SaveExistentPlaylistIntoFile) {
  model::Playlists data{{model::Playlist{
                             .index = 0,
                             .name = "Chill mix",
                             .songs =
                                 {
                                     model::Song{.filepath = "chilling 1.mp3"},
                                     model::Song{.filepath = "chilling 2.mp3"},
                                     model::Song{.filepath = "chilling 3.mp3"},
                                 },
                         },
                         {.index = 1,
                          .name = "JPop",
                          .songs =
                              {
                                  model::Song{.filepath = "some of the coolest jpop 1.mp3"},
                                  model::Song{.filepath = "some of the coolest jpop 2.mp3"},
                                  model::Song{.filepath = "some of the coolest jpop 3.mp3"},
                              }},
                         model::Playlist{
                             .index = 2,
                             .name = "Lofi",
                             .songs = {},
                         }}};

  EXPECT_CALL(*file_handler_mock_, ParsePlaylists(_))
      .WillOnce(DoAll(SetArgReferee<0>(data), Return(true)));

  block->OnEvent(ftxui::Event::F2);

  // Get JPop playlist, remove second song and add a new one
  model::Playlist playlist = data[1];
  playlist.songs.erase(std::next(playlist.songs.begin()));
  playlist.songs.emplace_back(model::Song{.filepath = "some of the coolest jpop 55.mp3"});

  interface::CustomEvent save_playlist = interface::CustomEvent::SavePlaylistsToFile(playlist);

  // Setup expectation for saving playlist
  model::Playlists expected_playlists{data[0], playlist, data[2]};
  EXPECT_CALL(*file_handler_mock_, SavePlaylists(expected_playlists)).WillOnce(Return(true));

  // Process custom event directly (in real life, it would be the playlist dialog sending it)
  GetPlaylistViewer()->OnCustomEvent(save_playlist);

  // Open all playlists
  std::string typed{"ljjjjljjjjl"};
  utils::QueueCharacterEvents(*block, typed);

  // Check for rendered screen
  ftxui::Render(*screen, block->Render());
  std::string rendered = utils::FilterAnsiCommands(screen->ToString());

  std::string expected = R"(
╭ F1:files  F2:playlist ─────────────╮
│  Chill mix [3]                     │
│    chilling 1.mp3                  │
│    chilling 2.mp3                  │
│    chilling 3.mp3                  │
│  JPop [3]                          │
│    some of the coolest jpop 1.mp3  │
│    some of the coolest jpop 3.mp3  │
│    some of the coolest jpop 55.mp3 │
│▶ Lofi [0]                          │
│                                    │
│                                    │
│                                    │
│                                    │
│   c create · o modify · d delete   │
╰────────────────────────────────────╯)";

  EXPECT_THAT(rendered, StrEq(expected));
}

/* ********************************************************************************************** */

TEST_F(SidebarTest, ReplaceSongUrlInPlaylists) {
  const std::string unavailable = "https://www.youtube.com/watch?v=unavailable";
  const std::string found = "https://www.youtube.com/watch?v=found";

  auto from_url = [](const std::string& artist, const std::string& title, const std::string& url) {
    return model::Song{
        .artist = artist, .title = title, .stream_info = model::StreamInfo{.base_url = url}};
  };

  model::Playlists data{
      model::Playlist{
          .index = 0,
          .name = "Outsider house",
          .songs = {from_url("wiv", "i love u.", unavailable),
                    from_url("wiv", "fly...", "https://www.youtube.com/watch?v=fly")},
      },
      model::Playlist{
          .index = 1,
          .name = "Chill mix",
          .songs = {model::Song{.filepath = "chilling 1.mp3"}},
      },
      model::Playlist{
          .index = 2,
          .name = "Favorites",
          .songs = {from_url("wiv", "i love u.", unavailable)},
      },
  };

  EXPECT_CALL(*file_handler_mock_, ParsePlaylists(_))
      .WillOnce(DoAll(SetArgReferee<0>(data), Return(true)));

  block->OnEvent(ftxui::Event::F2);
  block->OnEvent(ftxui::Event::F1);

  auto sidebar = std::static_pointer_cast<interface::Sidebar>(block);

  // Song is replaced in every playlist (even while playlists tab is not active), keeping the rest
  model::Playlists expected = data;
  expected[0].songs[0].stream_info->base_url = found;
  expected[2].songs[0].stream_info->base_url = found;

  model::Playlists saved;
  EXPECT_CALL(*file_handler_mock_, SavePlaylists(_))
      .WillOnce(DoAll(SaveArg<0>(&saved), Return(true)));

  sidebar->OnCustomEvent(interface::CustomEvent::ReplaceSongUrl(
      model::UrlReplacement{.previous = unavailable, .current = found}));

  // Songs are compared without their URL, so check it as well
  auto urls = [](const model::Playlists& playlists) {
    std::vector<std::string> result;
    for (const auto& playlist : playlists) {
      for (const auto& song : playlist.songs) {
        result.push_back(song.stream_info ? song.stream_info->base_url : song.filepath.string());
      }
    }
    return result;
  };

  EXPECT_EQ(saved, expected);
  EXPECT_EQ(urls(saved), urls(expected));

  // URL that is not in any playlist does not change anything
  EXPECT_CALL(*file_handler_mock_, SavePlaylists(_)).Times(0);

  sidebar->OnCustomEvent(interface::CustomEvent::ReplaceSongUrl(
      model::UrlReplacement{.previous = "https://www.youtube.com/watch?v=other", .current = found}));
}

/* ********************************************************************************************** */

TEST_F(SidebarTest, DeleteExistentPlaylist) {
  model::Playlists data{{model::Playlist{
                             .index = 0,
                             .name = "Chill mix",
                             .songs =
                                 {
                                     model::Song{.filepath = "chilling 1.mp3"},
                                     model::Song{.filepath = "chilling 2.mp3"},
                                     model::Song{.filepath = "chilling 3.mp3"},
                                 },
                         },
                         {.index = 1,
                          .name = "JPop",
                          .songs =
                              {
                                  model::Song{.filepath = "some of the coolest jpop 1.mp3"},
                                  model::Song{.filepath = "some of the coolest jpop 2.mp3"},
                                  model::Song{.filepath = "some of the coolest jpop 3.mp3"},
                              }},
                         model::Playlist{
                             .index = 2,
                             .name = "Lofi",
                             .songs = {},
                         }}};

  EXPECT_CALL(*file_handler_mock_, ParsePlaylists(_))
      .WillOnce(DoAll(SetArgReferee<0>(data), Return(true)));

  block->OnEvent(ftxui::Event::F2);

  model::QuestionData expected_question{
      .question = std::string("Do you want to delete \"" + data[0].name + "\"?"),
  };

  // Setup expectation for playlist operation
  EXPECT_CALL(*dispatcher,
              SendEvent(AllOf(Field(&interface::CustomEvent::id,
                                    interface::CustomEvent::Identifier::ShowQuestionDialog),
                              Field(&interface::CustomEvent::content,
                                    VariantWith<model::QuestionData>(expected_question)))))
      .WillOnce(Invoke([&](const interface::CustomEvent& event) {
        // Check that one of these callbacks (yes) are not null and callable
        const auto& question_content = event.GetContent<model::QuestionData>();
        EXPECT_TRUE(question_content.cb_yes);
        EXPECT_FALSE(question_content.cb_no);

        // Setup expectation for playlists to be saved on file
        auto playlists_to_save = data;
        playlists_to_save.erase(playlists_to_save.begin());

        EXPECT_CALL(*file_handler_mock_, SavePlaylists(playlists_to_save)).WillOnce(Return(true));
        question_content.cb_yes();

        // Check for rendered screen
        ftxui::Render(*screen, block->Render());
        std::string rendered = utils::FilterAnsiCommands(screen->ToString());

        std::string expected = R"(
╭ F1:files  F2:playlist ─────────────╮
│▶ JPop [3]                          │
│  Lofi [0]                          │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│   c create · o modify · d delete   │
╰────────────────────────────────────╯)";

        EXPECT_THAT(rendered, StrEq(expected));
      }));

  // Type keybind to show dialog for playlist modification
  block->OnEvent(ftxui::Event::Character('d'));
}

/* ********************************************************************************************** */

TEST_F(SidebarTest, StartEmptyAddNewPlaylistAndCheckButtonState) {
  model::Playlists data{};

  EXPECT_CALL(*file_handler_mock_, ParsePlaylists(_))
      .WillOnce(DoAll(SetArgReferee<0>(data), Return(true)));

  block->OnEvent(ftxui::Event::F2);

  // Check for rendered screen
  ftxui::Render(*screen, block->Render());
  std::string rendered = utils::FilterAnsiCommands(screen->ToString());

  std::string expected = R"(
╭ F1:files  F2:playlist ─────────────╮
│  No playlists, press c to create   │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│   c create · o modify · d delete   │
╰────────────────────────────────────╯)";

  EXPECT_THAT(rendered, StrEq(expected));

  // Check for buttons state
  EXPECT_FALSE(IsModifyButtonActive());
  EXPECT_FALSE(IsDeleteButtonActive());

  // Save a new playlist
  model::Playlist playlist{.index = 0,
                           .name = "Coding session",
                           .songs = {
                               model::Song{.filepath = "chilling 1.mp3"},
                               model::Song{.filepath = "chilling 2.mp3"},
                           }};

  interface::CustomEvent save_playlist = interface::CustomEvent::SavePlaylistsToFile(playlist);

  // Setup expectation for saving playlist
  model::Playlists expected_playlists{playlist};
  EXPECT_CALL(*file_handler_mock_, SavePlaylists(expected_playlists)).WillOnce(Return(true));

  // Process custom event directly (in real life, it would be the playlist dialog sending it)
  GetPlaylistViewer()->OnCustomEvent(save_playlist);

  // Redraw element on screen
  screen->Clear();
  ftxui::Render(*screen, block->Render());

  rendered = utils::FilterAnsiCommands(screen->ToString());

  expected = R"(
╭ F1:files  F2:playlist ─────────────╮
│▶ Coding session [2]                │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│   c create · o modify · d delete   │
╰────────────────────────────────────╯)";

  EXPECT_THAT(rendered, StrEq(expected));

  // Check for buttons state
  EXPECT_TRUE(IsModifyButtonActive());
  EXPECT_TRUE(IsDeleteButtonActive());

  model::QuestionData expected_question{
      .question = std::string("Do you want to delete \"" + playlist.name + "\"?"),
  };

  // Setup expectation for playlist operation
  EXPECT_CALL(*dispatcher,
              SendEvent(AllOf(Field(&interface::CustomEvent::id,
                                    interface::CustomEvent::Identifier::ShowQuestionDialog),
                              Field(&interface::CustomEvent::content,
                                    VariantWith<model::QuestionData>(expected_question)))))
      .WillOnce(Invoke([&](const interface::CustomEvent& event) {
        // Check that one of these callbacks (yes) are not null and callable
        const auto& question_content = event.GetContent<model::QuestionData>();
        EXPECT_TRUE(question_content.cb_yes);
        EXPECT_FALSE(question_content.cb_no);

        // Setup expectation for playlists to be saved on file
        EXPECT_CALL(*file_handler_mock_, SavePlaylists(model::Playlists{})).WillOnce(Return(true));
        question_content.cb_yes();
      }));

  // Type keybind to show dialog for playlist modification
  block->OnEvent(ftxui::Event::Character('d'));

  // Redraw element on screen
  screen->Clear();
  ftxui::Render(*screen, block->Render());

  rendered = utils::FilterAnsiCommands(screen->ToString());

  expected = R"(
╭ F1:files  F2:playlist ─────────────╮
│  No playlists, press c to create   │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│   c create · o modify · d delete   │
╰────────────────────────────────────╯)";

  EXPECT_THAT(rendered, StrEq(expected));

  // Check for buttons state
  EXPECT_FALSE(IsModifyButtonActive());
  EXPECT_FALSE(IsDeleteButtonActive());
}

/* ********************************************************************************************** */

TEST_F(SidebarTest, SaveNewPlaylistTwiceWithoutClosingDialog) {
  model::Playlists data{{model::Playlist{
                             .index = 0,
                             .name = "Chill mix",
                             .songs = {model::Song{.filepath = "chilling 1.mp3"}},
                         },
                         model::Playlist{
                             .index = 1,
                             .name = "Lofi",
                             .songs = {model::Song{.filepath = "lofi 1.mp3"}},
                         }}};

  EXPECT_CALL(*file_handler_mock_, ParsePlaylists(_))
      .WillOnce(DoAll(SetArgReferee<0>(data), Return(true)));

  block->OnEvent(ftxui::Event::F2);

  // New playlist must already have the index it will get in the list
  model::PlaylistOperation expected_operation{
      .action = model::PlaylistOperation::Operation::Create,
      .playlist = model::Playlist{.index = 2},
      .other_names = {"Chill mix", "Lofi"},
  };

  EXPECT_CALL(*dispatcher,
              SendEvent(AllOf(Field(&interface::CustomEvent::id,
                                    interface::CustomEvent::Identifier::ShowPlaylistManager),
                              Field(&interface::CustomEvent::content,
                                    VariantWith<model::PlaylistOperation>(expected_operation)))));

  block->OnEvent(ftxui::Event::Character('c'));

  // Save new playlist (in real life, it would be the playlist dialog sending it)
  model::Playlist playlist{.index = 2,
                           .name = "JPop",
                           .songs = {
                               model::Song{.filepath = "some of the coolest jpop 1.mp3"},
                               model::Song{.filepath = "some of the coolest jpop 2.mp3"},
                               model::Song{.filepath = "some of the coolest jpop 3.mp3"},
                           }};

  EXPECT_CALL(*file_handler_mock_, SavePlaylists(model::Playlists{data[0], data[1], playlist}))
      .WillOnce(Return(true));

  GetPlaylistViewer()->OnCustomEvent(interface::CustomEvent::SavePlaylistsToFile(playlist));

  // With dialog still open, remove two songs and save again, it must update the same playlist
  playlist.songs.pop_back();
  playlist.songs.pop_back();

  EXPECT_CALL(*file_handler_mock_, SavePlaylists(model::Playlists{data[0], data[1], playlist}))
      .WillOnce(Return(true));

  GetPlaylistViewer()->OnCustomEvent(interface::CustomEvent::SavePlaylistsToFile(playlist));
}

/* ********************************************************************************************** */

TEST_F(SidebarTest, CreatePlaylistAfterDeletingAnother) {
  model::Playlists data{{model::Playlist{
                             .index = 0,
                             .name = "Chill mix",
                             .songs = {model::Song{.filepath = "chilling 1.mp3"}},
                         },
                         model::Playlist{
                             .index = 1,
                             .name = "Lofi",
                             .songs = {model::Song{.filepath = "lofi 1.mp3"}},
                         }}};

  EXPECT_CALL(*file_handler_mock_, ParsePlaylists(_))
      .WillOnce(DoAll(SetArgReferee<0>(data), Return(true)));

  block->OnEvent(ftxui::Event::F2);

  // Delete first playlist
  model::QuestionData question;
  EXPECT_CALL(*dispatcher,
              SendEvent(Field(&interface::CustomEvent::id,
                              interface::CustomEvent::Identifier::ShowQuestionDialog)))
      .WillOnce(Invoke([&question](const interface::CustomEvent& event) {
        question = event.GetContent<model::QuestionData>();
      }));

  block->OnEvent(ftxui::Event::Character('d'));

  EXPECT_CALL(*file_handler_mock_, SavePlaylists(model::Playlists{data[1]}))
      .WillOnce(Return(true));

  ASSERT_TRUE(question.cb_yes);
  question.cb_yes();

  // New playlist must not reuse the index from the remaining one
  model::PlaylistOperation expected_operation{
      .action = model::PlaylistOperation::Operation::Create,
      .playlist = model::Playlist{.index = 2},
      .other_names = {"Lofi"},
  };

  EXPECT_CALL(*dispatcher,
              SendEvent(AllOf(Field(&interface::CustomEvent::id,
                                    interface::CustomEvent::Identifier::ShowPlaylistManager),
                              Field(&interface::CustomEvent::content,
                                    VariantWith<model::PlaylistOperation>(expected_operation)))));

  block->OnEvent(ftxui::Event::Character('c'));

  // Save new playlist and then modify it, remaining playlist must be kept untouched
  model::Playlist playlist{.index = 2,
                           .name = "JPop",
                           .songs = {
                               model::Song{.filepath = "some of the coolest jpop 1.mp3"},
                               model::Song{.filepath = "some of the coolest jpop 2.mp3"},
                           }};

  EXPECT_CALL(*file_handler_mock_, SavePlaylists(model::Playlists{data[1], playlist}))
      .WillOnce(Return(true));

  GetPlaylistViewer()->OnCustomEvent(interface::CustomEvent::SavePlaylistsToFile(playlist));

  playlist.songs.pop_back();

  EXPECT_CALL(*file_handler_mock_, SavePlaylists(model::Playlists{data[1], playlist}))
      .WillOnce(Return(true));

  GetPlaylistViewer()->OnCustomEvent(interface::CustomEvent::SavePlaylistsToFile(playlist));
}

/* ********************************************************************************************** */

TEST_F(SidebarTest, CheckForToggleSupport) {
  model::Playlists data{{model::Playlist{.index = 0,
                                         .name = "Chill mix",
                                         .songs = {
                                             model::Song{.filepath = "chilling 1.mp3"},
                                             model::Song{.filepath = "chilling 2.mp3"},
                                             model::Song{.filepath = "chilling 3.mp3"},
                                         }}}};

  EXPECT_CALL(*file_handler_mock_, ParsePlaylists(_))
      .WillOnce(DoAll(SetArgReferee<0>(data), Return(true)));

  block->OnEvent(ftxui::Event::F2);

  // Open all playlists
  std::string typed{"ll"};
  utils::QueueCharacterEvents(*block, typed);

  // Check for rendered screen
  ftxui::Render(*screen, block->Render());
  std::string rendered = utils::FilterAnsiCommands(screen->ToString());

  std::string expected = R"(
╭ F1:files  F2:playlist ─────────────╮
│▶ Chill mix [3]                     │
│    chilling 1.mp3                  │
│    chilling 2.mp3                  │
│    chilling 3.mp3                  │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│   c create · o modify · d delete   │
╰────────────────────────────────────╯)";

  EXPECT_THAT(rendered, StrEq(expected));

  typed = "hh";
  utils::QueueCharacterEvents(*block, typed);

  // Redraw element on screen
  screen->Clear();
  ftxui::Render(*screen, block->Render());

  rendered = utils::FilterAnsiCommands(screen->ToString());

  expected = R"(
╭ F1:files  F2:playlist ─────────────╮
│▶ Chill mix [3]                     │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│   c create · o modify · d delete   │
╰────────────────────────────────────╯)";

  EXPECT_THAT(rendered, StrEq(expected));

  // Toggle playlist
  block->OnEvent(ftxui::Event::Character(' '));

  // Redraw element on screen
  screen->Clear();
  ftxui::Render(*screen, block->Render());

  rendered = utils::FilterAnsiCommands(screen->ToString());

  expected = R"(
╭ F1:files  F2:playlist ─────────────╮
│▶ Chill mix [3]                     │
│    chilling 1.mp3                  │
│    chilling 2.mp3                  │
│    chilling 3.mp3                  │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│   c create · o modify · d delete   │
╰────────────────────────────────────╯)";

  EXPECT_THAT(rendered, StrEq(expected));

  // On song entry, nothing should happen when expanding
  typed = "jjl";
  utils::QueueCharacterEvents(*block, typed);

  // Redraw element on screen
  screen->Clear();
  ftxui::Render(*screen, block->Render());

  rendered = utils::FilterAnsiCommands(screen->ToString());

  expected = R"(
╭ F1:files  F2:playlist ─────────────╮
│  Chill mix [3]                     │
│    chilling 1.mp3                  │
│▶   chilling 2.mp3                  │
│    chilling 3.mp3                  │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│   c create · o modify · d delete   │
╰────────────────────────────────────╯)";

  EXPECT_THAT(rendered, StrEq(expected));

  // But collapsing hides songs from its playlist, and selects the playlist
  block->OnEvent(ftxui::Event::Character('h'));

  // Redraw element on screen
  screen->Clear();
  ftxui::Render(*screen, block->Render());

  rendered = utils::FilterAnsiCommands(screen->ToString());

  expected = R"(
╭ F1:files  F2:playlist ─────────────╮
│▶ Chill mix [3]                     │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│                                    │
│   c create · o modify · d delete   │
╰────────────────────────────────────╯)";

  EXPECT_THAT(rendered, StrEq(expected));
}

/* ********************************************************************************************** */

TEST_F(SidebarTest, CollapsePlaylistFromSongWithArrow) {
  model::Playlists data{{
      model::Playlist{.index = 0,
                      .name = "Chill mix",
                      .songs = {model::Song{.filepath = "chilling 1.mp3"},
                                model::Song{.filepath = "chilling 2.mp3"}}},
      model::Playlist{.index = 1, .name = "Lofi", .songs = {model::Song{.filepath = "lofi.mp3"}}},
  }};

  EXPECT_CALL(*file_handler_mock_, ParsePlaylists(_))
      .WillOnce(DoAll(SetArgReferee<0>(data), Return(true)));

  block->OnEvent(ftxui::Event::F2);

  // Show songs from second playlist and select its song
  block->OnEvent(ftxui::Event::ArrowDown);
  block->OnEvent(ftxui::Event::ArrowRight);
  block->OnEvent(ftxui::Event::ArrowDown);
  EXPECT_EQ(GetSelectedPlaylistEntry(), 2);

  block->OnEvent(ftxui::Event::ArrowLeft);
  EXPECT_EQ(GetSelectedPlaylistEntry(), 1);

  ftxui::Render(*screen, block->Render());
  std::string rendered = utils::FilterAnsiCommands(screen->ToString());

  EXPECT_THAT(rendered, HasSubstr("▶ Lofi [1]"));
  EXPECT_THAT(rendered, Not(HasSubstr("lofi.mp3")));
}

/* ********************************************************************************************** */

TEST_F(SidebarTest, NavigateBetweenPlaylists) {
  model::Playlists data{{
      model::Playlist{.index = 0,
                      .name = "Chill mix",
                      .songs = {model::Song{.filepath = "chilling 1.mp3"},
                                model::Song{.filepath = "chilling 2.mp3"}}},
      model::Playlist{.index = 1, .name = "Lofi", .songs = {model::Song{.filepath = "lofi.mp3"}}},
      model::Playlist{.index = 2, .name = "Rock", .songs = {model::Song{.filepath = "rock.mp3"}}},
  }};

  EXPECT_CALL(*file_handler_mock_, ParsePlaylists(_))
      .WillOnce(DoAll(SetArgReferee<0>(data), Return(true)));

  block->OnEvent(ftxui::Event::F2);

  // Show songs from first playlist (entries: Chill mix, 2 songs, Lofi, Rock)
  block->OnEvent(ftxui::Event::Character('l'));

  // Skip songs to select next playlist, until the last one
  block->OnEvent(ftxui::Event::Character(']'));
  EXPECT_EQ(GetSelectedPlaylistEntry(), 3);

  block->OnEvent(ftxui::Event::Character(']'));
  EXPECT_EQ(GetSelectedPlaylistEntry(), 4);

  EXPECT_FALSE(block->OnEvent(ftxui::Event::Character(']')));
  EXPECT_EQ(GetSelectedPlaylistEntry(), 4);

  block->OnEvent(ftxui::Event::Character('['));
  EXPECT_EQ(GetSelectedPlaylistEntry(), 3);

  // From a song, go to its own playlist
  block->OnEvent(ftxui::Event::Character('k'));
  EXPECT_EQ(GetSelectedPlaylistEntry(), 2);

  block->OnEvent(ftxui::Event::Character('['));
  EXPECT_EQ(GetSelectedPlaylistEntry(), 0);

  EXPECT_FALSE(block->OnEvent(ftxui::Event::Character('[')));
  EXPECT_EQ(GetSelectedPlaylistEntry(), 0);
}

/* ********************************************************************************************** */

TEST_F(SidebarTest, JumpToSongPlaying) {
  std::filesystem::path song_a{LISTDIR_PATH + std::string("/audio_player.cc")};
  std::filesystem::path song_b{LISTDIR_PATH + std::string("/block_sidebar.cc")};
  model::Playlists data{{
      model::Playlist{.index = 0,
                      .name = "Chill mix",
                      .songs = {model::Song{.filepath = song_a}, model::Song{.filepath = song_b}}},
      model::Playlist{.index = 1, .name = "Lofi", .songs = {model::Song{.filepath = song_a}}},
  }};

  EXPECT_CALL(*file_handler_mock_, ParsePlaylists(_))
      .WillRepeatedly(DoAll(SetArgReferee<0>(data), Return(true)));
  EXPECT_CALL(*file_handler_mock_, SavePlaylists(_)).WillRepeatedly(Return(true));

  auto sidebar = std::static_pointer_cast<interface::Sidebar>(block);
  auto play = [&](int index, const std::filesystem::path& file) {
    sidebar->OnCustomEvent(interface::CustomEvent::UpdateSongInfo(
        model::Song{.index = index, .filepath = file, .playlist = "Chill mix"}));
  };

  // Nothing is playing yet
  block->OnEvent(ftxui::Event::F2);
  EXPECT_FALSE(block->OnEvent(ftxui::Event::Character('i')));

  // User moved away, so selection is kept when song starts
  block->OnEvent(ftxui::Event::ArrowDown);
  play(0, song_a);
  EXPECT_EQ(GetSelectedPlaylistEntry(), 1);

  // Jump to song playing, showing songs from its playlist
  block->OnEvent(ftxui::Event::Character('i'));
  EXPECT_EQ(GetSelectedPlaylistEntry(), 1);

  ftxui::Render(*screen, block->Render());
  EXPECT_THAT(utils::FilterAnsiCommands(screen->ToString()), HasSubstr("▶   audio_player.cc"));

  // And selection follows the song playing again
  play(1, song_b);
  EXPECT_EQ(GetSelectedPlaylistEntry(), 2);
}

/* ********************************************************************************************** */

TEST_F(SidebarTest, NavigateToFirstAndLastEntryAsVim) {
  model::Playlists data{{
      model::Playlist{.index = 0, .name = "Chill mix"},
      model::Playlist{.index = 1, .name = "Lofi"},
      model::Playlist{.index = 2, .name = "Rock"},
  }};

  EXPECT_CALL(*file_handler_mock_, ParsePlaylists(_))
      .WillOnce(DoAll(SetArgReferee<0>(data), Return(true)));

  block->OnEvent(ftxui::Event::F2);

  block->OnEvent(ftxui::Event::Character('G'));
  EXPECT_EQ(GetSelectedPlaylistEntry(), 2);

  // A single key press does nothing
  EXPECT_TRUE(block->OnEvent(ftxui::Event::Character('g')));
  EXPECT_EQ(GetSelectedPlaylistEntry(), 2);

  // Any other key in between resets it
  block->OnEvent(ftxui::Event::Character('k'));
  block->OnEvent(ftxui::Event::Character('g'));
  EXPECT_EQ(GetSelectedPlaylistEntry(), 1);

  block->OnEvent(ftxui::Event::Character('g'));
  EXPECT_EQ(GetSelectedPlaylistEntry(), 0);

  // After going to first entry, it needs to be pressed twice again
  block->OnEvent(ftxui::Event::Character('j'));
  block->OnEvent(ftxui::Event::Character('g'));
  EXPECT_EQ(GetSelectedPlaylistEntry(), 1);
}

/* ********************************************************************************************** */

TEST_F(SidebarTest, NavigateHalfPage) {
  model::Playlist playlist{.index = 0, .name = "Long mix"};
  for (int i = 0; i < 30; ++i) {
    playlist.songs.push_back(model::Song{.filepath = "song " + std::to_string(i) + ".mp3"});
  }

  EXPECT_CALL(*file_handler_mock_, ParsePlaylists(_))
      .WillOnce(DoAll(SetArgReferee<0>(model::Playlists{playlist}), Return(true)));

  block->OnEvent(ftxui::Event::F2);
  block->OnEvent(ftxui::Event::Character('l'));

  // Box is only known after rendering
  ftxui::Render(*screen, block->Render());
  const ftxui::Box box = GetPlaylistsMenuBox();
  const int half_page = (box.y_max - box.y_min) / 2;
  ASSERT_GT(half_page, 0);

  const auto ctrl_d = ftxui::Event::Special({4});
  const auto ctrl_u = ftxui::Event::Special({21});

  block->OnEvent(ctrl_d);
  EXPECT_EQ(GetSelectedPlaylistEntry(), half_page);

  block->OnEvent(ctrl_d);
  EXPECT_EQ(GetSelectedPlaylistEntry(), 2 * half_page);

  block->OnEvent(ctrl_u);
  EXPECT_EQ(GetSelectedPlaylistEntry(), half_page);

  // Stop at first entry
  block->OnEvent(ctrl_u);
  block->OnEvent(ctrl_u);
  EXPECT_EQ(GetSelectedPlaylistEntry(), 0);
}

/* ********************************************************************************************** */

//! Tests for shortening current directory shown as title in files tab
TEST(ShortenPathTest, PathThatFits) {
  EXPECT_THAT(interface::shorten_path("/home/user/music", 16), StrEq("/home/user/music"));
}

TEST(ShortenPathTest, StartFromDirectorySeparator) {
  EXPECT_THAT(interface::shorten_path("/home/user/collection/electronic/artists/aphex", 30),
              StrEq(".../electronic/artists/aphex"));
}

TEST(ShortenPathTest, LastDirectoryLongerThanColumns) {
  EXPECT_THAT(interface::shorten_path("/home/user/a_really_long_folder_name_for_an_album", 20),
              StrEq("...name_for_an_album"));
}

TEST(ShortenPathTest, MultiByteAndFullWidthCharacters) {
  // Each accented letter takes a single column (and must never be split)
  EXPECT_THAT(interface::shorten_path("/home/Músicas clássicas", 12), StrEq("...clássicas"));

  // Full-width characters take two columns each
  EXPECT_THAT(interface::shorten_path("/home/音楽音楽音楽", 9), StrEq("...楽音楽"));
}

TEST(ShortenPathTest, NotEnoughColumns) {
  EXPECT_THAT(interface::shorten_path("/home/user", 2), StrEq(".."));
  EXPECT_THAT(interface::shorten_path("/home/user", 0), StrEq(""));
}

/* ********************************************************************************************** */

//! Tests for text animation used by menus to show long entries
TEST(TextAnimationTest, MoveWholeCharacterOnEachStep) {
  std::atomic<int> updates = 0;

  interface::TextAnimation animation;
  animation.cb_update = [&updates] { updates++; };

  // Wait until animation has moved text the given number of steps (or timeout)
  auto wait_steps = [&updates](int steps) {
    for (int i = 0; i < 100 && updates < steps; ++i) {
      std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
  };

  animation.Start("ção");
  EXPECT_THAT(animation.GetText(), StrEq("ção "));

  // Each step must move a whole character, even when it uses more than one byte
  wait_steps(1);
  EXPECT_THAT(animation.GetText(), StrEq("ão ç"));

  wait_steps(2);
  EXPECT_THAT(animation.GetText(), StrEq("o çã"));

  animation.Stop();
}

/* ********************************************************************************************** */

TEST_F(SidebarTest, ChangeThemeAfterCreation) {
  utils::ThemeGuard guard;

  const auto tab = utils::MarkerColor(1);
  const auto directory = utils::MarkerColor(2);
  const auto file = utils::MarkerColor(3);
  const auto button = utils::MarkerColor(4);
  const auto playlist = utils::MarkerColor(5);
  const auto cursor = utils::MarkerColor(6);
  const auto all = {tab, directory, file, button, playlist, cursor};

  // Selected entry uses colors from cursor, so a second playlist is needed to check its own color
  model::Playlists data{{
      model::Playlist{
          .index = 0,
          .name = "Chill mix",
          .songs = {model::Song{.filepath = LISTDIR_PATH + std::string("/audio_player.cc")}},
      },
      model::Playlist{
          .index = 1,
          .name = "Lofi",
          .songs = {model::Song{.filepath = LISTDIR_PATH + std::string("/audio_player.cc")}},
      },
  }};

  EXPECT_CALL(*file_handler_mock_, ParsePlaylists(_))
      .WillRepeatedly(DoAll(SetArgReferee<0>(data), Return(true)));

  // Block was created with default theme
  ftxui::Render(*screen, block->Render());
  for (const auto& color : all) EXPECT_FALSE(utils::HasColor(*screen, color));

  // Replace theme, the same block must use new colors on next render
  interface::Theme theme;
  theme.block.tab = utils::AllButtonStates(tab);
  theme.menu.directory = directory;
  theme.menu.file = file;
  theme.sidebar.button = utils::AllButtonStates(button);
  theme.menu.playlist = playlist;
  theme.menu.cursor = interface::Theme::State{.foreground = cursor, .background = cursor};
  interface::SetTheme(theme);

  ftxui::Render(*screen, block->Render());
  EXPECT_TRUE(utils::HasColor(*screen, tab));
  EXPECT_TRUE(utils::HasColor(*screen, directory));
  EXPECT_TRUE(utils::HasColor(*screen, file));
  EXPECT_TRUE(utils::HasColor(*screen, cursor));

  // Same thing for playlist viewer
  block->OnEvent(ftxui::Event::F2);

  ftxui::Render(*screen, block->Render());
  EXPECT_TRUE(utils::HasColor(*screen, button));
  EXPECT_TRUE(utils::HasColor(*screen, playlist));

  // And default theme can be set again
  interface::SetTheme(interface::GetThemes().front().colors);

  // Screen is cleared before every render by application, do the same here (as a default color
  // from theme means "do not change it", colors from previous render would be kept otherwise)
  screen->Clear();
  ftxui::Render(*screen, block->Render());
  for (const auto& color : all) EXPECT_FALSE(utils::HasColor(*screen, color));
}

}  // namespace
