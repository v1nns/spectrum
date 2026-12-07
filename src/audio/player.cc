#include "audio/player.h"

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <iomanip>
#include <numeric>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#ifndef SPECTRUM_DEBUG
#include "audio/driver/alsa.h"
#include "audio/driver/ffmpeg.h"
#include "web/driver/ytdlp_wrapper.h"
#else
#include "debug/dummy_decoder.h"
#include "debug/dummy_playback.h"
#include "debug/dummy_stream_fetcher.h"
#endif

#include "view/base/notifier.h"

namespace audio {

std::shared_ptr<Player> Player::Create(bool verbose, const model::Settings& settings,
                                       audio::Playback* playback, audio::Decoder* decoder,
                                       web::StreamFetcher* fetcher, bool asynchronous) {
  LOG("Create new instance of player");

#ifndef SPECTRUM_DEBUG
  // Create playback object
  auto pb = playback != nullptr ? std::unique_ptr<audio::Playback>(std::move(playback))
                                : std::make_unique<driver::Alsa>();

  // Create decoder object
  auto dc = decoder != nullptr ? std::unique_ptr<audio::Decoder>(std::move(decoder))
                               : std::make_unique<driver::FFmpeg>(verbose);

  // Create fetcher object
  auto ft = fetcher != nullptr ? std::unique_ptr<web::StreamFetcher>(std::move(fetcher))
                               : std::make_unique<driver::YtDlpWrapper>();

  // Cookies from browser are only read (by yt-dlp) when user asks for it
  driver::YtDlpWrapper::SetCookiesFromBrowser(settings.cookies_from_browser.value_or(""));

#else
  // Create playback object
  auto pb = std::make_unique<driver::DummyPlayback>();

  // Create decoder object
  auto dc = std::make_unique<driver::DummyDecoder>();

  // Create fetcher object
  auto ft = std::make_unique<driver::DummyStreamFetcher>();
#endif

  // Simply extend the Player class, as we do not want to expose the default constructor,
  // neither do we want to use std::make_shared explicitly calling operator new()
  struct MakeSharedEnabler : public Player {
    explicit MakeSharedEnabler(std::unique_ptr<audio::Playback>&& playback,
                               std::unique_ptr<audio::Decoder>&& decoder,
                               std::unique_ptr<web::StreamFetcher>&& fetcher)
        : Player(std::move(playback), std::move(decoder), std::move(fetcher)) {}
  };

  // Instantiate Player
  auto player = std::make_shared<MakeSharedEnabler>(std::move(pb), std::move(dc), std::move(ft));

  // Initialize internal components
  player->Init(asynchronous, settings.device.value_or(""));

  return player;
}

/* ********************************************************************************************** */

Player::Player(std::unique_ptr<audio::Playback>&& playback,
               std::unique_ptr<audio::Decoder>&& decoder,
               std::unique_ptr<web::StreamFetcher>&& fetcher)
    : playback_{std::move(playback)}, decoder_{std::move(decoder)}, fetcher_{std::move(fetcher)} {}

/* ********************************************************************************************** */

Player::~Player() {
  try {
    Exit();
  } catch (...) {
    // We don't mind about exceptions at this point in life
  }

  if (audio_loop_.joinable()) {
    audio_loop_.join();
  }
}

/* ********************************************************************************************** */

void Player::Init(bool asynchronous, const std::string& device) {
  LOG("Initialize player with async=", asynchronous, " device=", std::quoted(device));
  finished_ = false;
  device_ = device;

  // Open playback stream and configure desired parameters for playback
  error::Code result = CreatePlaybackStream(device_);

  // Device chosen by user may not be available anymore (e.g. it was disconnected)
  if (result != error::kSuccess && !device_.empty()) {
    WARN("Cannot use output device chosen by user, device=", std::quoted(device_));
    failed_device_ = std::exchange(device_, "");
    result = CreatePlaybackStream(device_);
  }

  if (result != error::kSuccess) {
    throw std::runtime_error("Cannot initialize playback stream in player");
  }

  if (asynchronous) {
    // Spawn thread for Audio player
    audio_loop_ = std::thread(&Player::AudioHandler, this);
  }
}

/* ********************************************************************************************** */

void Player::ResetMediaControl(error::Code result, bool error_parsing) {
  LOG("Reset media control with error code=", result);
  bool notify_finished = media_control_.state == State::Play;

  // Keep song file name, in case of error it is shown to user
  const std::string filename = curr_song_ ? curr_song_->filepath.filename().string() : "";

  // Clear internal data
  decoder_->ClearCache();
  media_control_.Reset();
  curr_song_.reset();

  // Song was stopped to skip to another one from playlist
  if (pending_skip_.has_value()) {
    media_control_.Push(*pending_skip_);
    pending_skip_.reset();
  }

  auto media_notifier = notifier_.lock();
  if (!media_notifier) return;

  if (result != error::kSuccess) {
    // Song information was already sent to UI (error happened while decoding), so clear it,
    // otherwise UI would keep showing information about a song that is not playing anymore
    if (!error_parsing) media_notifier->ClearSongInformation(true);

    // Site is refusing requests, so every other song from URL would also fail (and asking for
    // them could make it refuse requests for even longer)
    if (result == error::kStreamBlocked || result == error::kStreamBlockedWithCookies ||
        result == error::kStreamCookiesFailed) {
      WARN("Stop playlist, as requests for songs from URL are being refused");
      curr_playlist_.reset();
      failed_songs_ = 0;
    }

    // In case of error, notify about it
    media_notifier->NotifyError(result, filename);

    // Warning is not shown in a dialog (whose closing would play next song), so keep playing
    if (error::ApplicationError::GetLevel(result) == error::Level::Warning) {
      // But do not try every remaining song when they keep failing (e.g. no network to stream them)
      bool has_next_song = CanSkip(Command::SkipToNext());

      if (has_next_song && ++failed_songs_ >= kMaxFailedSongs) {
        WARN("Stop playlist, as ", failed_songs_.load(), " songs failed in a row");
        curr_playlist_.reset();
        failed_songs_ = 0;
        media_notifier->NotifyError(error::kTooManyFailedSongs, "");
      } else if (curr_playlist_) {
        // Do not repeat this song (even if repeat mode is set to it), as it would fail again
        media_control_.Push(Command::SkipToNext());
      }
    }

    return;
  }

  // If last state was "playing", it means we should notify that song has finished successfully
  if (notify_finished) {
    media_notifier->NotifySongState(
        model::Song::CurrentInformation{.state = model::Song::MediaState::Finished});
  }

  // Clear any song information from UI
  media_notifier->ClearSongInformation(!error_parsing);

  // Play next song only if this one has finished (otherwise, it was stopped or replaced by user)
  if (notify_finished) DequeueNextSongFromPlaylist();
}

/* ********************************************************************************************** */

bool Player::ChangePosition(const Command& command, int64_t& position) const {
  const int offset = command.GetContent<int>();

  if (command == Command::Identifier::SeekForward) {
    if ((position + offset) >= curr_song_->duration) return false;

    position += offset;
    return true;
  }

  if (position <= 0 || (position - offset) < 0) return false;

  position -= offset;
  return true;
}

/* ********************************************************************************************** */

void Player::AnchorPosition(int64_t position) {
  anchor_ms_ = static_cast<double>(position) * kMillisecondsPerSecond;
  written_ms_ = anchor_ms_;
  notified_ms_ = static_cast<uint32_t>(anchor_ms_);
}

/* ********************************************************************************************** */

void Player::SyncPosition(int64_t position) {
  const double decoded_ms = static_cast<double>(position) * kMillisecondsPerSecond;

  if (written_ms_ < decoded_ms - kPositionTolerance ||
      written_ms_ > decoded_ms + kMillisecondsPerSecond + kPositionTolerance) {
    LOG("Song position from samples written=", written_ms_, "ms does not match decoder=", position,
        "s, restart counting from it");
    AnchorPosition(position);
  }
}

/* ********************************************************************************************** */

uint32_t Player::GetHeardPosition() const {
  const double delay_ms = playback_->GetDelay() * kMillisecondsPerSecond / format_.sample_rate;
  return static_cast<uint32_t>(std::max(written_ms_ - delay_ms, anchor_ms_));
}

/* ********************************************************************************************** */

bool Player::HandleCommand(void* buffer, int size, void* analysis, int analysis_size,
                           int64_t& new_position, int& last_position) {
  auto command = media_control_.Pop();
  auto media_notifier = notifier_.lock();

  // Format of samples in buffer (it is not the one expected by playback anymore when command
  // changes output device to one that does not support it)
  const model::AudioFormat buffer_format = format_;

  if (media_control_.state == State::Stop || media_control_.state == State::Exit) {
    return false;
  }

  using Cmd = Command::Identifier;

  switch (command.GetId()) {
    case Command::Identifier::Play: {
      LOG("Audio handler received command requesting to play a new song");
      // Add play request back to queue
      media_control_.Push(command);

      // Stop current song
      media_control_.state = State::Stop;
      playback_->Stop();
      return false;
    } break;

    case Command::Identifier::PauseOrResume: {
      INFO("Audio handler received command to pause song");
      media_control_.state = TranslateCommand(command);

      // Samples still queued are discarded by pause, so get position before it
      const uint32_t heard_ms = GetHeardPosition();
      playback_->Pause();

      // As this thread can stay blocked for a long time, waiting for a command,
      // notify state to media controller
      if (media_notifier) {
        media_notifier->NotifySongState(model::Song::CurrentInformation{
            .state = model::Song::MediaState::Pause,
            .position = (uint32_t)last_position,
            .position_ms = heard_ms,
        });
      }

      // Block thread until receives one of the informed commands (ignoring skip commands when there
      // is no song to skip to)
      bool keep_executing = false;
      Command command_after_wait = Command::None();

      bool keep_waiting = false;
      bool position_changed = false;

      do {
        keep_executing = media_control_.WaitFor(
            Cmd::Play, Cmd::PauseOrResume, Cmd::Stop, Cmd::SkipToNext, Cmd::SkipToPrevious,
            Cmd::SetDevice, Cmd::SeekForward, Cmd::SeekBackward, Cmd::SetVolume,
            Cmd::UpdateAudioFilters);
        command_after_wait = media_control_.Pop();

        bool change_device = keep_executing && command_after_wait == Cmd::SetDevice;
        bool set_volume = keep_executing && command_after_wait == Cmd::SetVolume;
        bool update_filters = keep_executing && command_after_wait == Cmd::UpdateAudioFilters;
        bool skip =
            command_after_wait == Cmd::SkipToNext || command_after_wait == Cmd::SkipToPrevious;
        bool seek = keep_executing && (command_after_wait == Cmd::SeekForward ||
                                       command_after_wait == Cmd::SeekBackward);

        // Output device may be changed while song is paused
        if (change_device) ChangeDevice(command_after_wait.GetContent<std::string>());

        // Volume may also be changed while song is paused
        if (set_volume) {
          model::Volume value = command_after_wait.GetContent<model::Volume>();
          LOG("Audio handler changed volume while song is paused, value=", value);
          decoder_->SetVolume(value);
        }

        // Audio filters as well (song resumes with previous filters on error, but let user know)
        if (update_filters) {
          LOG("Audio handler updated audio filters while song is paused");
          auto value = command_after_wait.GetContent<model::EqualizerPreset>();

          if (auto result = decoder_->UpdateFilters(value); result != error::kSuccess) {
            ERROR("Cannot update audio filters, error=", result);
            if (media_notifier) media_notifier->NotifyError(result, "");
          }
        }

        // Song position may also be changed while song is paused (decoder only seeks to it when
        // song is resumed), so let interface know about it right away
        if (seek && ChangePosition(command_after_wait, new_position)) {
          LOG("Audio handler changed position while song is paused, position=", new_position);
          position_changed = true;
          last_position = static_cast<int>(new_position);
          AnchorPosition(new_position);

          if (media_notifier) {
            media_notifier->NotifySongState(model::Song::CurrentInformation{
                .state = model::Song::MediaState::Pause,
                .position = (uint32_t)last_position,
                .position_ms = notified_ms_,
            });
          }
        }

        keep_waiting =
            keep_executing &&
            (change_device || set_volume || update_filters || seek ||
             (skip && !CanSkip(command_after_wait)));
      } while (keep_waiting);

      // Received command different from PauseOrResume
      if (!keep_executing || command_after_wait != Cmd::PauseOrResume) {
        INFO("Audio handler received command to ", command_after_wait);

        bool play_new_song = command_after_wait == Cmd::Play ||
                             command_after_wait == Cmd::SkipToNext ||
                             command_after_wait == Cmd::SkipToPrevious;

        // Stop current song (if interrupted by a new song, it must not be notified as finished)
        media_control_.state = play_new_song ? State::Stop : TranslateCommand(command_after_wait);

        if (command_after_wait == Cmd::Play) {
          LOG("Re-adding command to play new song in the queue");
          media_control_.Push(command_after_wait);
        } else if (play_new_song) {
          // Skip request selects the song to play after stopping this one
          pending_skip_ = command_after_wait;
        }

        // User stopped playing, so there is no next song to play
        if (command_after_wait == Cmd::Stop) curr_playlist_.reset();

        playback_->Stop();
        return false;
      }

      INFO("Audio handler received command to resume song");
      media_control_.state = State::Play;

      // Site would refuse to read the rest of stream (e.g. when reconnecting), so stop decoding it
      // to open it again from the same position (none of the samples in buffer are played)
      if (IsStreamExpired()) {
        INFO("Streaming URL expired while song was paused, fetch it again to resume playing");
        reopen_stream_ = true;
        return false;
      }

      playback_->Prepare();

      // Samples in buffer are from the position where song was paused, so do not play them when
      // position was changed in the meantime (decoder seeks to it before the next samples)
      if (position_changed) return true;
    } break;

    case Command::Identifier::SkipToNext:
    case Command::Identifier::SkipToPrevious: {
      if (!CanSkip(command)) {
        LOG("Audio handler received command to ", command, ", but there is no song to skip to");
        break;
      }

      INFO("Audio handler received command to ", command);
      // Skip request selects the song to play after stopping this one
      pending_skip_ = command;

      // Stop current song
      media_control_.state = State::Stop;
      playback_->Stop();
      return false;
    } break;

    case Command::Identifier::Stop:
    case Command::Identifier::Exit: {
      INFO("Audio handler received command to ", command);
      media_control_.state = TranslateCommand(command);
      playback_->Stop();

      // User stopped playing, so there is no next song to play
      if (command == Command::Identifier::Stop) curr_playlist_.reset();
      return false;
    } break;

    case Command::Identifier::SeekForward:
    case Command::Identifier::SeekBackward: {
      LOG("Audio handler received command to ", command, " with value=", command.GetContent<int>());

      if (ChangePosition(command, new_position)) {
        AnchorPosition(new_position);

        // Decoder may take a while to seek to the new position (e.g. on streams)
        if (media_notifier) media_notifier->NotifySongSeek();

        // Seeking reads from stream again, which site would refuse once its URL has expired, so
        // stop decoding it to open it again from the new position
        if (IsStreamExpired()) {
          INFO("Streaming URL expired, fetch it again to seek to position=", new_position);
          last_position = static_cast<int>(new_position);
          reopen_stream_ = true;
          return false;
        }

        return true;
      }
    } break;

    case Command::Identifier::SetVolume: {
      model::Volume value = command.GetContent<model::Volume>();
      LOG("Audio handler received command to set volume with value=", value);
      decoder_->SetVolume(value);
    } break;

    case Command::Identifier::SetDevice: {
      LOG("Audio handler received command to change output device");
      ChangeDevice(command.GetContent<std::string>());
    } break;

    case Command::Identifier::UpdateAudioFilters: {
      model::EqualizerPreset value = command.GetContent<model::EqualizerPreset>();
      LOG("Audio handler received command to update audio filters");

      // Song keeps playing with previous filters, but let user know about it
      if (auto result = decoder_->UpdateFilters(value); result != error::kSuccess) {
        ERROR("Cannot update audio filters, error=", result);
        if (auto media_notifier = notifier_.lock(); media_notifier) {
          media_notifier->NotifyError(result, "");
        }
      }
    } break;

    default:
      break;
  }

  // Samples in buffer cannot be played by the new output device, so discard them and ask decoder
  // for samples in the format that it expects
  if (format_ != buffer_format) {
    LOG("Format expected by playback has changed from ", buffer_format, " to ", format_);

    if (auto result = decoder_->SetOutputFormat(format_); result != error::kSuccess) {
      ERROR("Cannot change output format on decoder, stop playing song, error=", result);
      playback_error_ = result;
      return false;
    }

    return true;
  }

  // Send raw information to media controller to run audio analysis
  if (media_notifier) {
    // Analysis must use samples not affected by volume (if available), so spectrum visualizer
    // keeps working even when audio is muted. Otherwise, samples sent to playback may be used, but
    // only when they are in the format expected by analysis
    if (analysis != nullptr) {
      media_notifier->SendAudioRaw(static_cast<const int16_t*>(analysis),
                                   analysis_size * kNumberChannels);
    } else if (format_ == kAnalysisFormat) {
      media_notifier->SendAudioRaw(static_cast<const int16_t*>(buffer), size * kNumberChannels);
    }
  }

  // Write samples to playback (stop playing song if it fails, e.g. output device disconnected)
  if (auto result = playback_->AudioCallback(buffer, size); result != error::kSuccess) {
    ERROR("Cannot write samples to playback, stop playing song, error=", result);
    playback_error_ = result;
    return false;
  }

  // Samples written are from the position given by decoder
  SyncPosition(new_position);
  written_ms_ += size * kMillisecondsPerSecond / format_.sample_rate;

  // Notify song state to graphical interface (when position changes by a second, or often enough
  // for interface to follow song closely, e.g. synced lyrics)
  const uint32_t heard_ms = GetHeardPosition();

  if (last_position != new_position ||
      std::abs(static_cast<int64_t>(heard_ms) - notified_ms_) >= kPositionInterval) {
    last_position = static_cast<int>(new_position);
    notified_ms_ = heard_ms;

    if (media_notifier) {
      media_notifier->NotifySongState(model::Song::CurrentInformation{
          .state = model::Song::MediaState::Play,
          .position = (uint32_t)last_position,
          .position_ms = heard_ms,
      });
    }
  }

  return true;
}

/* ********************************************************************************************** */

void Player::AudioHandler() {
  util::Logger::SetThreadName("audio");
  LOG("Start audio handler thread");
  fetcher_->Init();

  using Cmd = Command::Identifier;

  // Block this thread until UI informs us a song to play
  while (media_control_.WaitFor(Cmd::Play, Cmd::SkipToNext, Cmd::SkipToPrevious, Cmd::PlayNext,
                                Cmd::SetDevice, Cmd::SetVolume, Cmd::UpdateAudioFilters)) {
    auto command = media_control_.Pop();

    // Output device may be changed while there is no song playing
    if (command == Cmd::SetDevice) {
      ChangeDevice(command.GetContent<std::string>());
      continue;
    }

    // Volume and audio filters as well (e.g. changed while song was opening, and then it failed)
    if (command == Cmd::SetVolume) {
      model::Volume value = command.GetContent<model::Volume>();
      LOG("Audio handler changed volume while there is no song playing, value=", value);
      decoder_->SetVolume(value);
      continue;
    }

    if (command == Cmd::UpdateAudioFilters) {
      LOG("Audio handler updated audio filters while there is no song playing");
      auto value = command.GetContent<model::EqualizerPreset>();

      if (auto result = decoder_->UpdateFilters(value); result != error::kSuccess) {
        ERROR("Cannot update audio filters, error=", result);
        if (auto media_notifier = notifier_.lock(); media_notifier) {
          media_notifier->NotifyError(result, "");
        }
      }
      continue;
    }

    // Select song to play (if any)
    auto song = SelectSong(command);
    if (!song.has_value()) continue;

    // Update internal media state and initialize current song
    media_control_.state = State::Play;
    curr_song_ = std::make_unique<model::Song>(std::move(*song));
    // Song information is only filled after opening it, so just let user know where it comes from
    LOG("Audio handler received new song to play from ", curr_song_->stream_info
                                                             ? curr_song_->stream_info->base_url
                                                             : curr_song_->filepath.string());

    // Attempt to parse song (file may not have a supported extension or failed to fetch URL)
    bool interrupted = false;
    error::Code result = OpenSong(interrupted);

    // Streaming information may be the one kept from the last time that this song was played, and
    // its URL may not be accepted anymore, so fetch it again (only once)
    if (result != error::kSuccess && curr_song_->stream_info.has_value() &&
        fetcher_->Forget(*curr_song_)) {
      LOG("Fetch streaming information again, as the one kept for song could not be used");
      decoder_->ClearCache();
      result = OpenSong(interrupted);
    }

    // Video may not be available anymore (e.g. removed, or blocked where user is), so play another
    // video with the same song instead
    if (result == error::kStreamUnavailable && curr_song_->stream_info.has_value()) {
      result = OpenAlternative(interrupted);
    }

    // Song was stopped (or replaced) before it could be opened
    if (interrupted) {
      ResetMediaControl(error::kSuccess, /* error_parsing= */ true);
      continue;
    }

    // Playback is asked to use the format from song, and decoder must create samples in the format
    // expected by playback (which depends on what is supported by output device)
    if (result == error::kSuccess) result = ConfigureOutput(*curr_song_);

    // In case of error, reset media controls and notify terminal UI with error
    if (result != error::kSuccess) {
      ResetMediaControl(result, /* error_parsing= */ true);
      continue;  // we don't wanna keep in this loop anymore, so wait for next song!
    }

    failed_songs_ = 0;
    // Full path is logged only here (other messages refer to its filename)
    INFO("Playing song=", *curr_song_,
         curr_song_->stream_info ? "" : " path=" + curr_song_->filepath.string());

    {
      // Otherwise, it is a supported audio extension, send detailed audio information to UI
      if (auto media_notifier = notifier_.lock(); media_notifier) {
        // Notify interface about new song
        media_notifier->NotifySongInformation(*curr_song_);
        NotifyAudioOutput();
      }
    }

    int position = -1;  // in seconds
    AnchorPosition(0);

    // Position to resume decoding from (when stream is opened again), and the last one resumed
    int64_t resume_at = 0;
    int64_t last_resumed = -1;

    while (true) {
      // Inform playback driver to be ready to play
      playback_->Prepare();

      // To keep decoding audio, return true in lambda function
      result = decoder_->Decode(
          period_size_ / 2, [this, &position, &resume_at](void* buffer, int size, void* analysis,
                                                          int analysis_size, int64_t& new_position) {
            // Decoder always starts from the beginning, so seek before playing anything
            if (resume_at > 0) {
              new_position = std::exchange(resume_at, 0);
              return true;
            }

            return HandleCommand(buffer, size, analysis, analysis_size, new_position, position);
          });

      // Decoding stops without error when playback fails, so report it from here
      if (result == error::kSuccess) result = std::exchange(playback_error_, error::kSuccess);

      // Let UI know how much was read from URL (before stream is closed, or opened again)
      if (uint64_t bytes = decoder_->GetBytesRead(); bytes > 0 && curr_song_->stream_info) {
        if (auto media_notifier = notifier_.lock(); media_notifier) {
          media_notifier->NotifyStreamUsage(bytes);
        }
      }

      // Song keeps playing, but its stream must be opened again (decoding was stopped on resume or
      // seek, as streaming URL has expired)
      const bool playing = result == error::kSuccess && media_control_.state == State::Play &&
                           curr_song_->stream_info.has_value();
      const bool reopen = std::exchange(reopen_stream_, false) && playing;

      // Stream may also end before song does, without any error from decoder (e.g. connection was
      // lost and its URL is not accepted anymore, so only the samples already read were played)
      const bool ended_early =
          !reopen && playing && position + kStreamEndTolerance < curr_song_->duration;
      if (!reopen && !ended_early) break;

      if (ended_early) {
        // Opening it again would end at the same position (e.g. song is shorter than informed)
        if (position <= last_resumed) {
          WARN("Stream ended again at position=", position, " before song duration=",
               curr_song_->duration);
          result = error::kStreamInterrupted;
          break;
        }

        INFO("Stream ended at position=", position, " before song duration=", curr_song_->duration,
             ", fetch it again to resume playing");
        last_resumed = position;
      }

      // Let user know why song does not play for a while (until stream is opened again)
      auto media_notifier = notifier_.lock();
      if (media_notifier) media_notifier->NotifyStreamWait(true);

      fetcher_->Forget(*curr_song_);
      decoder_->ClearCache();
      result = OpenSong(interrupted);

      // Song keeps the same information, so interface is not notified about it again
      if (result == error::kSuccess && !interrupted) result = ConfigureOutput(*curr_song_);
      if (media_notifier) media_notifier->NotifyStreamWait(false);
      if (result != error::kSuccess || interrupted) break;

      resume_at = std::max(position, 0);
      AnchorPosition(resume_at);
    }

    // Reached end of song, this may be originated from one of these situations:
    //  1. naturally;
    //  2. forced to stop/exit by user;
    //  3. error from fetching streaming info;
    //  4. error from decoding;
    //  5. error from playback;
    ResetMediaControl(result);
  }

  LOG("Finish audio handler thread");
  fetcher_->Finish();
  finished_ = true;
}

/* ********************************************************************************************** */

void Player::DequeueNextSongFromPlaylist() {
  if (!curr_playlist_) return;

  // Song is selected only when command is handled (or playlist is cleared, if there is no next
  // song)
  media_control_.Push(Command::PlayNext());
}

/* ********************************************************************************************** */

void Player::ApplyShuffle() {
  if (!curr_playlist_ || shuffled_ == shuffle_) return;
  shuffled_ = shuffle_;

  if (shuffled_) {
    LOG("Shuffle next songs from playlist");
    std::shuffle(order_.begin() + static_cast<std::ptrdiff_t>(curr_position_) + 1, order_.end(),
                 random_engine_);
    return;
  }

  // Back to original order, continuing from current song
  LOG("Restore original order of songs from playlist");
  std::size_t current = order_[curr_position_];
  std::iota(order_.begin(), order_.end(), 0);
  curr_position_ = current;
}

/* ********************************************************************************************** */

std::optional<model::Song> Player::SelectSong(const Command& command) {
  switch (command.GetId()) {
    case Command::Identifier::Play: {
      // Single song is played as a queue containing only itself (so it can be repeated)
      auto playlist =
          std::holds_alternative<model::Song>(command.content)
              ? model::Playlist{.index = -1, .songs = {command.GetContent<model::Song>()}}
              : command.GetContent<model::Playlist>();

      if (playlist.IsEmpty()) {
        ERROR("Received playlist without any song to play");
        return std::nullopt;
      }

      INFO("Start playing playlist=", playlist);
      curr_playlist_ = std::move(playlist);
      order_.resize(curr_playlist_->songs.size());
      std::iota(order_.begin(), order_.end(), 0);
      curr_position_ = 0;
      shuffled_ = false;
    } break;

    case Command::Identifier::PlayNext:
      // Current song has finished, so play it again
      if (curr_playlist_ && repeat_ == model::RepeatMode::One) break;
      [[fallthrough]];

    case Command::Identifier::SkipToNext: {
      if (!CanSkip(Command::SkipToNext())) {
        // No need to keep this anymore, so reset it
        if (curr_playlist_) LOG("Clearing playlist, as it does not contain any other song");
        curr_playlist_.reset();
        return std::nullopt;
      }

      // Wrap around (when last song from playlist is reached, repeat mode is set to all songs)
      curr_position_ = (curr_position_ + 1) % order_.size();
    } break;

    case Command::Identifier::SkipToPrevious: {
      if (!CanSkip(command)) return std::nullopt;

      // On first song, simply play it again
      if (curr_position_ > 0) --curr_position_;
    } break;

    default:
      return std::nullopt;
  }

  // Shuffle next songs, if enabled
  ApplyShuffle();

  std::size_t index = order_[curr_position_];
  LOG("Select song from playlist at position=", curr_position_, " (index=", index, ")");

  model::Song song = curr_playlist_->songs[index];
  if (!curr_playlist_->name.empty()) song.playlist = curr_playlist_->name;

  return song;
}

/* ********************************************************************************************** */

bool Player::CanSkip(const Command& command) {
  if (!curr_playlist_) return false;

  // Shuffle may have been enabled/disabled in the meantime
  ApplyShuffle();

  // Previous is always possible (on first song, it is played again)
  if (command == Command::Identifier::SkipToPrevious) return true;

  return command == Command::Identifier::SkipToNext &&
         (curr_position_ + 1 < order_.size() || repeat_ == model::RepeatMode::All);
}

/* ********************************************************************************************** */

bool Player::WaitStreamAvailable() {
  using std::chrono::system_clock;

  if (!curr_song_->stream_info.has_value()) return true;

  const system_clock::time_point available{curr_song_->stream_info->available_at};
  const auto now = system_clock::now();
  if (available <= now) return true;

  INFO("Wait for stream to be available, seconds=",
       std::chrono::duration_cast<std::chrono::seconds>(available - now).count() + 1);

  auto media_notifier = notifier_.lock();
  if (media_notifier) media_notifier->NotifyStreamWait(true);

  using Cmd = Command::Identifier;
  std::optional<Command> command;

  {
    // Only commands that would stop current song interrupt it (others are handled once it plays)
    std::unique_lock lock(media_control_.mutex);
    media_control_.notifier.wait_until(lock, available, [this, &command] {
      if (media_control_.state == State::Exit) return true;

      for (const Command& cmd : media_control_.queue) {
        bool skip = cmd == Cmd::SkipToNext || cmd == Cmd::SkipToPrevious;

        if (cmd == Cmd::Play || cmd == Cmd::Stop || (skip && CanSkip(cmd))) {
          command = cmd;
          return true;
        }
      }

      return false;
    });
  }

  if (media_notifier) media_notifier->NotifyStreamWait(false);

  if (media_control_.state == State::Exit) return false;
  if (!command.has_value()) return true;

  INFO("Audio handler received command to ", *command, " while waiting for stream");

  // Same as when song is playing: new song to play is kept in queue, skip request selects the song
  // to play after stopping this one, and stop request means there is no next song to play
  if (*command == Cmd::SkipToNext || *command == Cmd::SkipToPrevious) pending_skip_ = *command;
  if (*command == Cmd::Stop) curr_playlist_.reset();

  media_control_.state = State::Stop;
  return false;
}

/* ********************************************************************************************** */

bool Player::IsStreamExpired() const {
  if (!curr_song_->stream_info.has_value()) return false;

  const std::chrono::seconds expires_at = curr_song_->stream_info->expires_at;
  if (expires_at.count() == 0) return false;

  const auto now = std::chrono::duration_cast<std::chrono::seconds>(
      std::chrono::system_clock::now().time_since_epoch());

  return now + kExpirationMargin >= expires_at;
}

/* ********************************************************************************************** */

error::Code Player::OpenSong(bool& interrupted) {
  error::Code result = error::kSuccess;

  // Get streaming information if song contains a valid URL
  if (curr_song_->stream_info.has_value()) result = fetcher_->ExtractInfo(*curr_song_);

  return result == error::kSuccess ? OpenDecoder(interrupted) : result;
}

/* ********************************************************************************************** */

error::Code Player::OpenDecoder(bool& interrupted) {
  // Stream may not be accepted yet, and user may ask for something else in the meantime
  interrupted = !WaitStreamAvailable();

  return interrupted ? error::kSuccess : decoder_->Open(*curr_song_);
}

/* ********************************************************************************************** */

error::Code Player::OpenAlternative(bool& interrupted) {
  std::vector<std::string> urls;

  if (error::Code result = fetcher_->FindAlternatives(*curr_song_, urls);
      result != error::kSuccess) {
    ERROR("Cannot search for another video with the same song, error=", result);
    return result;
  }

  const model::Song original = *curr_song_;
  error::Code result = error::kStreamUnavailable;

  for (const auto& url : urls) {
    LOG("Song is not available, attempt to play it from url=", url);

    *curr_song_ = original;
    curr_song_->stream_info = model::StreamInfo{.base_url = url};

    // Only another unavailable video is worth trying the next one (e.g. requests are refused)
    result = fetcher_->ExtractInfo(*curr_song_);
    if (result != error::kStreamUnavailable) break;
  }

  if (result != error::kSuccess) {
    *curr_song_ = original;
    return result;
  }

  const model::UrlReplacement replacement{
      .previous = original.stream_info->base_url,
      .current = curr_song_->stream_info->base_url,
  };

  INFO("Replace song URL=", replacement);

  // Next time that this song is played from current playlist, it uses the new URL right away
  if (curr_playlist_) {
    for (auto& song : curr_playlist_->songs) {
      if (song.stream_info.has_value() && song.stream_info->base_url == replacement.previous) {
        song.stream_info->base_url = replacement.current;
      }
    }
  }

  if (auto media_notifier = notifier_.lock(); media_notifier) {
    media_notifier->NotifySongReplaced(replacement);
    media_notifier->NotifyError(error::kStreamReplaced, "");
  }

  return OpenDecoder(interrupted);
}

/* ********************************************************************************************** */

void Player::ChangeDevice(const std::string& device) {
  INFO("Change output device to ", std::quoted(device));

  if (error::Code result = CreatePlaybackStream(device); result != error::kSuccess) {
    ERROR("Cannot change output device, error=", result);

    // Previous playback stream was already released, so create it again
    if (CreatePlaybackStream(device_) != error::kSuccess) {
      ERROR("Cannot use previous output device");
    }

    if (auto media_notifier = notifier_.lock(); media_notifier) {
      media_notifier->NotifyError(error::kOpenDeviceFailed, device);
    }

    return;
  }

  device_ = device;

  // Current song (if any) is played by another device, which may not expect the same format
  if (curr_song_) NotifyAudioOutput();
}

/* ********************************************************************************************** */

error::Code Player::CreatePlaybackStream(const std::string& device) {
  error::Code result = playback_->CreatePlaybackStream(device);
  return result == error::kSuccess ? ConfigurePlayback() : result;
}

/* ********************************************************************************************** */

void Player::NotifyAudioOutput() {
  auto media_notifier = notifier_.lock();
  if (!media_notifier) return;

  media_notifier->NotifyAudioOutput(
      model::AudioOutput{.device = playback_->GetDevice(), .format = format_});
}

/* ********************************************************************************************** */

error::Code Player::ConfigurePlayback() {
  error::Code result = playback_->ConfigureParameters(desired_format_);
  if (result != error::kSuccess) return result;

  // Device may not support it, so decoder must create samples in the format that it expects
  format_ = playback_->GetFormat();

  // This value is used to decide buffer size for song decoding
  period_size_ = static_cast<int>(playback_->GetPeriodSize());

  return error::kSuccess;
}

/* ********************************************************************************************** */

error::Code Player::ConfigureOutput(const model::Song& song) {
  model::AudioFormat desired = desired_format_;

  // Sample rate may not be known (in this case, keep using the one from the last song)
  if (song.sample_rate > 0) desired.sample_rate = song.sample_rate;

  // Playback stream is configured again only when needed, as songs played in a row usually have
  // the same format (e.g. the ones from an album)
  if (desired != desired_format_) {
    INFO("Change desired format from ", desired_format_, " to ", desired);
    const model::AudioFormat previous = std::exchange(desired_format_, desired);

    if (error::Code result = ConfigurePlayback(); result != error::kSuccess) {
      ERROR("Cannot configure playback with desired format, error=", result);

      // Playback stream cannot be used anymore, so create it again with the previous format
      desired_format_ = previous;

      if (CreatePlaybackStream(device_) != error::kSuccess) {
        ERROR("Cannot create playback stream again");
      }

      return result;
    }
  }

  return decoder_->SetOutputFormat(format_);
}

/* ********************************************************************************************** */

void Player::RegisterInterfaceNotifier(const std::shared_ptr<interface::Notifier>& notifier) {
  LOG("Register new interface notifier");
  notifier_ = notifier;

  // Now it is possible to let user know about device that could not be used on initialization
  if (notifier && !failed_device_.empty()) {
    notifier->NotifyError(error::kOpenDeviceFailed, std::exchange(failed_device_, ""));
  }
}

/* ********************************************************************************************** */

void Player::Play(const std::filesystem::path& filepath) {
  LOG("Add command to queue: \"Play\" (filepath=", std::quoted(filepath.string()), ")");
  media_control_.Push(Command::Play(model::Song{.filepath = filepath}));
  failed_songs_ = 0;
}

/* ********************************************************************************************** */

void Player::Play(const model::Playlist& playlist) {
  LOG("Add command to queue: \"Play\" (playlist=", playlist, ")");
  media_control_.Push(Command::Play(playlist));
  failed_songs_ = 0;
}

/* ********************************************************************************************** */

void Player::PauseOrResume() {
  LOG("Add command to queue: ",
      std::quoted(media_control_.state == State::Play ? "Pause" : "Resume"));
  media_control_.Push(Command::PauseOrResume());
}

/* ********************************************************************************************** */

void Player::Stop() {
  LOG("Add command to queue: Stop");
  media_control_.Push(Command::Stop());
}

/* ********************************************************************************************** */

void Player::SetAudioVolume(const model::Volume& value) {
  INFO("Set audio volume with value=", value);

  // Set volume direcly or add new command to audio queue, based on current media state
  switch (media_control_.state) {
    // If state is idle, there is no music playing
    case State::Idle: {
      error::Code result = decoder_->SetVolume(value);

      // Notify error
      if (result != error::kSuccess) {
        auto media_notifier = notifier_.lock();
        if (media_notifier) {
          media_notifier->NotifyError(result, "");
        }
      }
    } break;

    // Otherwise, add command to queue
    case State::Play:
    case State::Pause:
    case State::Stop:
      media_control_.Push(Command::SetVolume(value));
      break;

    default:
      break;
  }
}

/* ********************************************************************************************** */

model::Volume Player::GetAudioVolume() const {
  LOG("Get audio volume");
  return decoder_->GetVolume();
}

/* ********************************************************************************************** */

void Player::SeekForwardPosition(int value) {
  LOG("Add command to queue: \"SeekForward\" (with value=", value, ")");
  media_control_.Push(Command::SeekForward(value));
}

/* ********************************************************************************************** */

void Player::SeekBackwardPosition(int value) {
  LOG("Add command to queue: \"SeekBackward\" (with value=", value, ")");
  media_control_.Push(Command::SeekBackward(value));
}

/* ********************************************************************************************** */

void Player::ApplyAudioFilters(const model::EqualizerPreset& filters) {
  LOG("Apply updated audio filters");

  // Set audio filters direcly or add new command to audio queue, based on current media state
  switch (media_control_.state) {
    // If state is idle, there is no music playing
    case State::Idle: {
      error::Code result = decoder_->UpdateFilters(filters);

      // Notify error
      if (result != error::kSuccess) {
        auto media_notifier = notifier_.lock();
        if (media_notifier) {
          media_notifier->NotifyError(result, "");
        }
      }
    } break;

    // Otherwise, add command to queue
    case State::Play:
    case State::Pause:
    case State::Stop:
      media_control_.Push(Command::UpdateAudioFilters(filters));
      break;

    default:
      break;
  }
}

/* ********************************************************************************************** */

void Player::DequeueNextSong() {
  // Error may not have stopped current song (e.g. failed to update audio filters), so keep it
  if (media_control_.state != State::Idle) {
    LOG("Song is still playing, do not dequeue next song from playlist");
    return;
  }

  LOG("Add command to queue: \"SkipToNext\" (to dequeue next song from playlist)");
  media_control_.Push(Command::SkipToNext());
}

/* ********************************************************************************************** */

void Player::SkipToNext() {
  LOG("Add command to queue: \"SkipToNext\"");
  media_control_.Push(Command::SkipToNext());
}

/* ********************************************************************************************** */

void Player::SkipToPrevious() {
  LOG("Add command to queue: \"SkipToPrevious\"");
  media_control_.Push(Command::SkipToPrevious());
}

/* ********************************************************************************************** */

void Player::SetRepeatMode(model::RepeatMode mode) {
  INFO("Set repeat mode=", mode);
  repeat_ = mode;
}

/* ********************************************************************************************** */

void Player::SetShuffle(bool enabled) {
  INFO("Set shuffle=", enabled);
  shuffle_ = enabled;
}

/* ********************************************************************************************** */

void Player::SetAudioDevice(const std::string& device) {
  LOG("Add command to queue: \"SetDevice\" (device=", std::quoted(device), ")");
  media_control_.Push(Command::SetDevice(device));
}

/* ********************************************************************************************** */

model::AudioDevices Player::GetAudioDevices() const {
  LOG("Get audio devices");
  return playback_->ListDevices();
}

/* ********************************************************************************************** */

void Player::Exit() {
  if (finished_) {
    // Player already exited from audio loop
    return;
  }

  LOG("Add command to queue: \"Exit\"");
  media_control_.Push(Command::Exit());
}

}  // namespace audio
