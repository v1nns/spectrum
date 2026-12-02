/**
 * \file
 * \brief  Class for media controller
 */

#ifndef INCLUDE_MIDDLEWARE_MEDIA_CONTROLLER_H_
#define INCLUDE_MIDDLEWARE_MEDIA_CONTROLLER_H_

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <queue>

#include "audio/base/analyzer.h"
#include "audio/base/notifier.h"
#include "audio/player.h"
#include "model/application_error.h"
#include "model/audio_format.h"
#include "model/player_status.h"
#include "model/song.h"
#include "view/base/event_dispatcher.h"
#include "view/base/notifier.h"

//! Forward declaration
namespace interface {
class Terminal;
}

namespace audio {
class Player;
}

#ifdef ENABLE_TESTS
namespace {
class MediaControllerTest;
}
#endif

namespace middleware {

/**
 * @brief Receives notifications from user events and take action upon these events, like for
 * example, ask for player to play/pause the highlighted song.
 *
 * It is important to highlight that this class is like a middleware to send/receive stuff between
 * UI and Player. And for that, it was designed to split these functionalities into
 * Audio Notifier (UI->Player) and Interface Notifier (Player->UI).
 */
class MediaController : public audio::Notifier, public interface::Notifier {
  //! Duration of fade-in animation applied to spectrum bars when a new song starts playing
  static constexpr std::chrono::milliseconds kFadeInDuration{1000};

  //! Time to wait for audio samples after a seek, before clearing spectrum bars (so they are kept
  //! as they are when seek is fast enough, like on local files)
  static constexpr std::chrono::milliseconds kSeekGracePeriod{100};

  //! Number of times per second that spectrum bars are analyzed and sent to UI while song plays
  static constexpr int kFrameRate = 60;

  //! Maximum audio data kept for analysis (older data is dropped, so bars never lag behind song)
  static constexpr std::chrono::milliseconds kMaxBufferedAudio{250};

  //! Format of audio samples received for analysis (16-bit stereo samples at 44.1 kHz)
  static constexpr model::AudioFormat kAnalysisFormat{};

  /**
   * @brief Construct a new MediaController object
   * @param dispatcher Event dispatcher for Interface
   * @param player Interface to Audio player
   */
  explicit MediaController(const std::shared_ptr<interface::EventDispatcher>& dispatcher,
                           const std::shared_ptr<audio::AudioControl>& player_ctl,
                           std::unique_ptr<driver::Analyzer>&& analyzer);

 public:
  /**
   * @brief Factory method: Create, initialize internal components and return MediaController object
   * @param terminal Event dispatcher for Interface
   * @param player Interface to Audio player
   * @param bars Maximum number of bars that will be returned as output from the Audio Analysis
   * @param analyzer Pass analyzer to be used within Analysis thread (optional)
   * @param asynchronous Run Audio Analysis as a thread (default is true)
   * @return std::shared_ptr<MediaController> MediaController instance
   */
  static std::shared_ptr<MediaController> Create(
      const std::shared_ptr<interface::EventDispatcher>& terminal,
      const std::shared_ptr<audio::AudioControl>& player, int number_bars,
      driver::Analyzer* analyzer = nullptr, bool asynchronous = true);

  /**
   * @brief Destroy the MediaController object
   */
  ~MediaController() override;

  /**
   * @brief Exit from Audio Analysis loop
   */
  void Exit();

  /**
   * @brief Get a copy of the last known player status (may be called from any thread)
   * @return Player status
   */
  model::PlayerStatus GetStatus() const;

  //! Called with player status (from the thread that has changed it, so it must not block)
  using StatusListener = std::function<void(const model::PlayerStatus&)>;

  /**
   * @brief Set callback to receive the current player status, and the new one every time it changes
   * @param listener Callback (or null, to stop receiving it)
   */
  void SetStatusListener(StatusListener listener);

  /* ******************************************************************************************** */
  //! Internal operations
 private:
  /**
   * @brief Initialize internal components for MediaController object
   * @param number_bars Maximum number of bars to result from frequency analysis
   * @param asynchronous Run Audio Analysis as a thread
   */
  void Init(int number_bars, bool asynchronous);

  /**
   * @brief Main-loop function to analyze input stream and send result to UI
   */
  void AnalysisHandler();

  /* ******************************************************************************************** */
  //! Actions received from UI and sent to Player
 public:
  /**
   * @brief Receive a notification from view that a file has been selected. In other words, user may
   * want to play a music. Notify Audio Player about this.
   * @param file Complete filepath to file entry selected in block
   */
  void NotifyFileSelection(const std::filesystem::path& file) override;

  /**
   * @brief Notify Audio Player to pause current song
   */
  void Pause() override;

  /**
   * @brief Notify Audio Player to resume the current song
   * @param run_animation Flag to execute regain animation before resuming song on audio player
   */
  void Resume(bool run_animation) override;

  /**
   * @brief Notify Audio thread to stop the current song
   */
  void Stop() override;

  /**
   * @brief Notify Audio Player to set volume
   */
  void SetVolume(model::Volume value) override;

  /**
   * @brief Notify Audio Player to resize quantity of frequency bars as result from audio analysis
   * @param value Maximum quantity of frequency bars
   */
  void ResizeAnalysisOutput(int value) override;

  /**
   * @brief Notify Audio Player to seek forward position in current playing song
   * @param value Offset value
   */
  void SeekForwardPosition(int value) override;

  /**
   * @brief Notify Audio Player to seek backward position in current playing song
   * @param value Offset value
   */
  void SeekBackwardPosition(int value) override;

  /**
   * @brief Notify Audio Player to apply audio filters in the audio chain
   * @param frequencies Vector of audio filters
   */
  void ApplyAudioFilters(const model::EqualizerPreset& frequencies) override;

  /**
   * @brief Notify Audio Player about playlist selected by user on Terminal User Interface (TUI)
   * @param playlist Song queue
   */
  void NotifyPlaylistSelection(const model::Playlist& playlist) override;

  /**
   * @brief Notify Audio Player about error dialog closed by user
   */
  void NotifyErrorDialogClosed() override;

  /**
   * @brief Notify Audio Player to play next song from playlist
   */
  void SkipToNextSong() override;

  /**
   * @brief Notify Audio Player to play previous song from playlist
   */
  void SkipToPreviousSong() override;

  /**
   * @brief Notify Audio Player about repeat mode selected by user
   * @param mode Repeat mode
   */
  void SetRepeatMode(model::RepeatMode mode) override;

  /**
   * @brief Notify Audio Player about shuffle state selected by user
   * @param enabled Shuffle state
   */
  void SetShuffle(bool enabled) override;

  /**
   * @brief Notify Audio Player about output device selected by user
   * @param device Name of output device (empty to let Audio Player choose it)
   */
  void SetAudioDevice(const std::string& device) override;

  /**
   * @brief Get output devices available on Audio Player
   * @return Output devices
   */
  model::AudioDevices GetAudioDevices() override;

  /* ******************************************************************************************** */
  //! Actions received from Player and sent to UI

  /**
   * @brief Notify UI to clear any info about the song that was playing previously
   * @param playing Last media state
   */
  void ClearSongInformation(bool playing) override;

  /**
   * @brief Inform UI that Audio player loaded song with success by sending its information
   * @param info Detailed information about audio data from the current song
   */
  void NotifySongInformation(const model::Song& info) override;

  /**
   * @brief Notify UI with new state information from current song
   * @param curr_info Updated state information
   */
  void NotifySongState(const model::Song::CurrentInformation& curr_info) override;

  /**
   * @brief Clear spectrum bars if Audio player takes too long to seek position in current song
   */
  void NotifySongSeek() override;

  /**
   * @brief Let UI know that song from URL is waiting until its stream may be played
   * @param waiting True when it starts waiting, false when it stops
   */
  void NotifyStreamWait(bool waiting) override;

  /**
   * @brief Send raw audio samples to UI
   * @param buffer Audio samples
   * @param size Sample count
   */
  void SendAudioRaw(const int16_t* buffer, int size) override;

  /**
   * @brief Notify UI with error code from some background operation
   * @param code Application error code
   */
  void NotifyError(error::Code code, const std::string& detail) override;

  /**
   * @brief Notify UI with audio output used to play current song
   * @param output Output device in use and format of audio samples sent to it
   */
  void NotifyAudioOutput(const model::AudioOutput& output) override;

  /**
   * @brief Notify UI with audio data read from song played from URL
   * @param bytes Number of bytes read
   */
  void NotifyStreamUsage(uint64_t bytes) override;

  /**
   * @brief Notify UI that URL from current song was replaced by another one with the same song
   * @param replacement Previous URL and the one played instead
   */
  void NotifySongReplaced(const model::UrlReplacement& replacement) override;

  /* ******************************************************************************************** */
  //! Audio analysis
 private:
  /**
   * @brief Commands list (used for internal control)
   */
  enum class Command {
    None = 10000,
    RunClearAnimation = 10002,
    RunRegainAnimation = 10003,
    Exit = 10004,
    WaitForSeek = 10005,
  };

  /**
   * @brief An structure for data synchronization considering external events (wait for audio data
   * from player to run some frequency analysis)
   */
  struct AnalysisDataSynced {
    std::mutex mutex;                  //!< Control access for internal resources
    std::condition_variable notifier;  //!< Conditional variable to block thread

    std::queue<Command> queue;  //!< Queue with media control commands

    std::deque<double> buffer;  //!< Input buffer with raw audio data

    /**
     * @brief Get the oldest slice from raw audio data to run frequency analysis. Before that,
     * audio data exceeding the maximum size is dropped (the oldest one)
     *
     * @param size Chunk size
     * @param max_size Maximum size for audio data kept in buffer
     * @return Vector containing raw audio data (smaller than chunk size when buffer runs out)
     */
    std::vector<double> GetBuffer(size_t size, size_t max_size) {
      std::unique_lock lock(mutex);
      if (buffer.size() > max_size) buffer.erase(buffer.begin(), buffer.end() - max_size);

      const auto last = buffer.begin() + std::min(size, buffer.size());

      std::vector<double> output(buffer.begin(), last);
      buffer.erase(buffer.begin(), last);

      return output;
    }

    /**
     * @brief Append raw audio data sent by Audio Player to internal buffer
     *
     * @param input Array with raw data
     * @param size Array size
     */
    void Append(const int16_t* input, int size) {
      std::unique_lock lock(mutex);
      std::deque<double>::const_iterator end = buffer.end();

      buffer.insert(end, input, input + size);
      notifier.notify_one();
    }

    /**
     * @brief Push command to media controller queue
     * @param cmd Command
     */
    void Push(const Command cmd) {
      std::unique_lock lock(mutex);

      // Clear queue in case of exit request
      if (cmd == Command::Exit) {
        if (queue.size() == 1 && queue.front() == cmd) {
          // Don't do anything else
          return;
        }
        std::queue<Command>().swap(queue);
      }

      // Audio data received so far is not going to be heard (e.g. song was paused or its position
      // has changed), so it must not be analyzed
      if (cmd == Command::RunClearAnimation || cmd == Command::WaitForSeek) buffer.clear();

      queue.push(cmd);
      notifier.notify_one();
    }

    /**
     * @brief Pop command from media controller queue
     * @return Command
     */
    Command Pop() {
      std::unique_lock lock(mutex);
      if (queue.empty()) return Command::None;

      auto cmd = queue.front();
      queue.pop();

      return cmd;
    }

    /**
     * @brief Block thread until player sends an event and media controller translate it into a
     * command, or until it is time to analyze a new frame (only while there is audio data to
     * analyze, otherwise thread is kept blocked).
     *
     * @param next_frame Timestamp when next frame must be analyzed
     * @return True if thread should keep working, False if not
     */
    bool WaitForCommandOrFrame(const std::chrono::steady_clock::time_point& next_frame) {
      std::unique_lock lock(mutex);

      while (queue.empty()) {
        if (buffer.empty()) {
          notifier.wait(lock);
        } else if (notifier.wait_until(lock, next_frame) == std::cv_status::timeout) {
          break;
        }
      }

      return queue.empty() || queue.front() != Command::Exit;
    }

    /**
     * @brief Block thread until player sends a command or audio data, or reaches timeout
     * @param timeout Timestamp deadline
     *
     * @return True if thread unlocked by command or audio data, False if reached timeout
     */
    bool WaitForCommandOrUntil(
        const std::chrono::time_point<std::chrono::system_clock,
                                      std::chrono::duration<long double, std::nano>>& timeout) {
      std::unique_lock lock(mutex);
      notifier.wait_until(lock, timeout, [this]() {
        // No command or audio data in queue
        return !queue.empty() || !buffer.empty();
      });

      return !queue.empty() || !buffer.empty();
    }
  };

  /* ******************************************************************************************** */
  //! Audio visualizer animation

  //! Execute clear animation based on the most recent analyzed data
  void ProcessClearAnimation(const std::vector<double>& data);

  //! Execute regain animation based on old data from before the clear animation
  void ProcessRegainAnimation(const std::vector<double>& data);

  /* ******************************************************************************************** */
  //! Utility

  //! Get event dispatcher
  std::shared_ptr<interface::EventDispatcher> GetDispatcher() const;

  //! Get audio player
  std::shared_ptr<audio::AudioControl> GetPlayer() const;

  //! Change player status, with exclusive access to it
  template <typename Updater>
  void UpdateStatus(Updater&& updater) {
    std::scoped_lock lock(status_mutex_);
    updater(status_);

    // Called with exclusive access, so listener receives all changes in the same order
    if (status_listener_) status_listener_(status_);
  }

  /* ******************************************************************************************** */
  //! Variables
  std::weak_ptr<interface::EventDispatcher> dispatcher_;  //!< Send events to UI blocks
  std::weak_ptr<audio::AudioControl> player_ctl_;         //!< Send events to control Audio Player

  std::unique_ptr<driver::Analyzer> analyzer_;  //!< Run FFTs on audio raw data to get spectrum

  std::thread analysis_loop_;  //!< Execute audio-analysis function as a thread

  AnalysisDataSynced sync_data_;  //!< Controls the audio data synchronization

  bool finished_;  //!< Flag to control when media controller shouldn't process any new requisitions

  //! Flag set when a new song starts playing, so analysis thread starts fade-in animation
  std::atomic<bool> fade_in_pending_ = false;

  //! Flag set when song position is changed while paused, as bars kept from before the pause do
  //! not match the position where song is resumed
  std::atomic<bool> seek_while_paused_ = false;

  mutable std::mutex status_mutex_;  //!< Control access to player status
  model::PlayerStatus status_;       //!< Last known player status (updated by UI and audio threads)
  StatusListener status_listener_;   //!< Callback to notify every change on player status

  /* ******************************************************************************************** */
  //! Friend class for testing purpose

#ifdef ENABLE_TESTS
  friend class ::MediaControllerTest;
#endif
};

}  // namespace middleware
#endif  // INCLUDE_MIDDLEWARE_MEDIA_CONTROLLER_H_
