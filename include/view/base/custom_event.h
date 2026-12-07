/**
 * \file
 * \brief Structure for a custom event
 */

#ifndef INCLUDE_VIEW_BASE_CUSTOM_EVENT_H_
#define INCLUDE_VIEW_BASE_CUSTOM_EVENT_H_

#include <cstdint>
#include <filesystem>
#include <variant>
#include <vector>

#include "model/audio_filter.h"
#include "model/audio_output.h"
#include "model/bar_animation.h"
#include "model/block_identifier.h"
#include "model/playlist.h"
#include "model/playlist_operation.h"
#include "model/question_data.h"
#include "model/remote_command.h"
#include "model/repeat_mode.h"
#include "model/song.h"
#include "model/stream_info.h"
#include "model/volume.h"

namespace interface {

/**
 * @brief Interface for custom events to be handled by blocks
 */
struct CustomEvent {
  // Possible group type events (it determines event direction)
  enum class Type {
    FromInterfaceToAudioThread = 40000,
    FromAudioThreadToInterface = 40001,
    FromInterfaceToInterface = 40002,
  };

  //! Identifier for all existing events
  enum class Identifier {
    // Events from audio thread to interface
    ClearSongInfo = 50000,
    UpdateVolume = 50001,
    UpdateSongInfo = 50002,
    UpdateSongState = 50003,
    DrawAudioSpectrum = 50004,
    UpdateAudioOutput = 50005,
    UpdateStreamWait = 50006,
    UpdateStreamUsage = 50007,
    ReplaceSongUrl = 50008,

    // Events from interface to audio thread
    NotifyFileSelection = 60000,
    PauseSong = 60001,
    ResumeSong = 60002,
    StopSong = 60003,
    SetAudioVolume = 60004,
    ResizeAnalysis = 60005,
    SeekForwardPosition = 60006,
    SeekBackwardPosition = 60007,
    ApplyAudioFilters = 60008,
    NotifyPlaylistSelection = 60009,
    NotifyDialogClosed = 60010,
    SkipToNextPlaylistSong = 60011,
    SkipToPreviousPlaylistSong = 60012,
    SetRepeatMode = 60013,
    SetShuffle = 60014,
    SetAudioDevice = 60015,

    // Events from interface to interface
    Refresh = 70000,
    EnableGlobalEvent = 70001,
    DisableGlobalEvent = 70002,
    ChangeBarAnimation = 70003,
    ShowHelper = 70004,
    CalculateNumberOfBars = 70005,
    SetPreviousFocused = 70006,
    SetNextFocused = 70007,
    SetFocused = 70008,
    PlaySong = 70009,
    ToggleFullscreen = 70010,
    UpdateBarWidth = 70011,
    ShowPlaylistManager = 70014,
    SavePlaylistsToFile = 70015,
    ShowQuestionDialog = 70016,
    Exit = 70017,
    ShowWarning = 70018,
    RunRemoteCommand = 70019,
  };

  //! Overloaded operators
  bool operator==(const Identifier& other) const { return id == other; }
  bool operator!=(const Identifier& other) const { return !operator==(other); }

  //! Output custom event to ostream
  friend std::ostream& operator<<(std::ostream& out, const CustomEvent::Identifier& id);
  friend std::ostream& operator<<(std::ostream& out, const CustomEvent& e);

  //! Possible events (from audio thread to interface)
  static CustomEvent ClearSongInfo();
  static CustomEvent UpdateVolume(const model::Volume& sound_volume);
  static CustomEvent UpdateSongInfo(const model::Song& info);
  static CustomEvent UpdateSongState(const model::Song::CurrentInformation& new_state);
  static CustomEvent DrawAudioSpectrum(const std::vector<double>& data);
  static CustomEvent UpdateAudioOutput(const model::AudioOutput& output);
  static CustomEvent UpdateStreamWait(bool waiting);
  static CustomEvent UpdateStreamUsage(uint64_t bytes);
  static CustomEvent ReplaceSongUrl(const model::UrlReplacement& replacement);

  //! Possible events (from interface to audio thread)
  static CustomEvent NotifyFileSelection(const std::filesystem::path& file_path);
  static CustomEvent PauseSong();
  static CustomEvent ResumeSong(bool run_animation);
  static CustomEvent StopSong();
  static CustomEvent SetAudioVolume(const model::Volume& sound_volume);
  static CustomEvent ResizeAnalysis(int bars);
  static CustomEvent SeekForwardPosition(int offset);
  static CustomEvent SeekBackwardPosition(int offset);
  static CustomEvent ApplyAudioFilters(const model::EqualizerPreset& filters);
  static CustomEvent NotifyPlaylistSelection(const model::Playlist& playlist);
  static CustomEvent NotifyDialogClosed();
  static CustomEvent SkipToNextPlaylistSong();
  static CustomEvent SkipToPreviousPlaylistSong();
  static CustomEvent SetRepeatMode(model::RepeatMode mode);
  static CustomEvent SetShuffle(bool enabled);
  static CustomEvent SetAudioDevice(const std::string& device);

  //! Possible events (from interface to interface)
  static CustomEvent Refresh();
  static CustomEvent EnableGlobalEvent();
  static CustomEvent DisableGlobalEvent();
  static CustomEvent ChangeBarAnimation(const model::BarAnimation& animation);
  static CustomEvent ShowHelper();
  static CustomEvent CalculateNumberOfBars(int number);
  static CustomEvent SetPreviousFocused();
  static CustomEvent SetNextFocused();
  static CustomEvent SetFocused(const model::BlockIdentifier& id);
  static CustomEvent PlaySong();
  static CustomEvent ToggleFullscreen();
  static CustomEvent UpdateBarWidth();
  static CustomEvent ShowPlaylistManager(const model::PlaylistOperation& operation);
  static CustomEvent SavePlaylistsToFile(const model::Playlist& changed_playlist);
  static CustomEvent ShowQuestionDialog(const model::QuestionData& data);

  static CustomEvent Exit();
  static CustomEvent ShowWarning(const std::string& message);
  static CustomEvent RunRemoteCommand(const model::RemoteRequest& request);

  //! Possible types for content
  using Content =
      std::variant<std::monostate, model::Song, model::Volume, model::Song::CurrentInformation,
                   std::filesystem::path, std::vector<double>, int, model::EqualizerPreset,
                   model::BarAnimation, model::BlockIdentifier, model::Playlist,
                   model::PlaylistOperation, model::QuestionData, bool, std::string,
                   model::RepeatMode, model::RemoteRequest, model::AudioOutput, uint64_t,
                   model::UrlReplacement>;

  //! Getter for event identifier
  Identifier GetId() const { return id; }

  //! Generic getter for event content
  template <typename T>
  T GetContent() const {
    if (std::holds_alternative<T>(content)) {
      return std::get<T>(content);
    }

    return T();
  }

  //! Variables
  // P.S. removed private keyword, otherwise wouldn't be possible to use C++ brace initialization
  Type type;        //!< Event group type
  Identifier id;    //!< Unique type identifier for Event
  Content content;  //!< Wrapper for content
};

}  // namespace interface
#endif  // INCLUDE_VIEW_BASE_CUSTOM_EVENT_H_
