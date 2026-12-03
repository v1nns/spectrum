/**
 * \file
 * \brief  All error codes from application in a single map
 */

#ifndef INCLUDE_MODEL_APPLICATION_ERROR_H_
#define INCLUDE_MODEL_APPLICATION_ERROR_H_

#include <algorithm>
#include <array>
#include <cassert>
#include <cstdint>
#include <string_view>

namespace error {

//! To make life easier in the first versions, error is simple an int
using Code = int;

//! Base value for each group of errors (codes from a group are offsets added to it)
static constexpr Code kGeneralErrors = 0;
static constexpr Code kTerminalErrors = 100;
static constexpr Code kDirectoryErrors = 200;
static constexpr Code kSongErrors = 300;
static constexpr Code kAlsaErrors = 400;
static constexpr Code kFfmpegErrors = 500;
static constexpr Code kPlaylistErrors = 600;
static constexpr Code kStreamErrors = 700;
static constexpr Code kWebErrors = 800;

//! Everything fine!
static constexpr Code kSuccess = kGeneralErrors;
static constexpr Code kUnknownError = kGeneralErrors + 1;

//! Terminal errors
static constexpr Code kTerminalInitialization = kTerminalErrors + 1;
static constexpr Code kTerminalColorsUnavailable = kTerminalErrors + 2;

//! File and directory navigation
static constexpr Code kAccessDirFailed = kDirectoryErrors + 1;

//! Song errors
static constexpr Code kInvalidFile = kSongErrors + 1;
static constexpr Code kFileNotSupported = kSongErrors + 2;
static constexpr Code kFileCompressionNotSupported = kSongErrors + 3;
static constexpr Code kUnknownNumOfChannels = kSongErrors + 4;
static constexpr Code kInconsistentHeaderInfo = kSongErrors + 5;
static constexpr Code kCorruptedData = kSongErrors + 6;

//! ALSA driver errors
static constexpr Code kSetupAudioParamsFailed = kAlsaErrors + 1;
static constexpr Code kPlaybackFailed = kAlsaErrors + 2;
static constexpr Code kOpenDeviceFailed = kAlsaErrors + 3;

//! FFMPEG driver errors
static constexpr Code kDecodeFileFailed = kFfmpegErrors + 1;
static constexpr Code kSeekFrameFailed = kFfmpegErrors + 2;
static constexpr Code kEqualizerFailed = kFfmpegErrors + 3;

//! Playlist errors
static constexpr Code kTooManyFailedSongs = kPlaylistErrors + 1;

//! Streaming errors
static constexpr Code kStreamFetchFailed = kStreamErrors + 1;
static constexpr Code kStreamFetcherNotFound = kStreamErrors + 2;
static constexpr Code kStreamBlocked = kStreamErrors + 3;
static constexpr Code kStreamUnavailable = kStreamErrors + 4;
static constexpr Code kStreamTimedOut = kStreamErrors + 5;
static constexpr Code kStreamBlockedWithCookies = kStreamErrors + 6;
static constexpr Code kStreamCookiesFailed = kStreamErrors + 7;
static constexpr Code kStreamInterrupted = kStreamErrors + 8;
static constexpr Code kStreamReplaced = kStreamErrors + 9;

//! Web errors
static constexpr Code kUrlNotFound = kWebErrors + 1;
static constexpr Code kUrlUnavailable = kWebErrors + 2;

//! How error is presented to user
enum class Level : std::uint8_t {
  Critical,  //!< Shown in a dialog, user must close it to continue
  Warning,   //!< Shown briefly, without interrupting user
};

/* ********************************************************************************************** */

/**
 * @brief Class holding the map with all possible errors that may occur during application lifetime
 */
class ApplicationError {
 private:
  //! Single entry for error
  struct Message {
    Code code;                 //!< Error code
    Level level;               //!< How error is presented to user
    std::string_view message;  //!< Error message
  };

  //! Array similar to a map and contains all "mapped" errors (pun intended)
  static constexpr std::array<Message, 28> kErrorMap{{
      {kTerminalInitialization, Level::Critical, "Cannot initialize screen"},
      {kTerminalColorsUnavailable, Level::Critical, "No support to change colors"},
      {kAccessDirFailed, Level::Warning, "Cannot access directory"},
      {kInvalidFile, Level::Warning, "Invalid file"},
      {kFileNotSupported, Level::Warning, "File not supported"},
      {kFileCompressionNotSupported, Level::Warning, "Decoding compressed file is not supported"},
      {kUnknownNumOfChannels, Level::Warning,
       "File does not seem to be neither mono nor stereo (perhaps multi-track or corrupted)"},
      {kInconsistentHeaderInfo, Level::Warning, "Header data is inconsistent"},
      {kCorruptedData, Level::Warning, "File is corrupted"},
      {kSetupAudioParamsFailed, Level::Critical, "Cannot set audio parameters"},
      {kPlaybackFailed, Level::Critical,
       "Cannot play audio on output device (was it disconnected?)"},
      {kOpenDeviceFailed, Level::Warning, "Cannot use audio output device"},
      {kDecodeFileFailed, Level::Warning, "Cannot decode song"},
      {kSeekFrameFailed, Level::Warning, "Cannot seek frame in song"},
      {kEqualizerFailed, Level::Warning, "Cannot apply equalizer settings"},
      {kTooManyFailedSongs, Level::Critical, "Several songs failed in a row, playlist was stopped"},
      {kStreamFetchFailed, Level::Warning, "Cannot fetch song from URL"},
      {kStreamFetcherNotFound, Level::Warning, "Cannot play song from URL, yt-dlp was not found"},
      {kStreamBlocked, Level::Critical,
       "YouTube is refusing requests from this network, try again later or set "
       "cookies_from_browser (README)"},
      {kStreamBlockedWithCookies, Level::Critical,
       "YouTube is refusing requests even with cookies from browser, try again later"},
      {kStreamCookiesFailed, Level::Critical,
       "Cannot read cookies from browser, check cookies_from_browser in settings"},
      {kStreamUnavailable, Level::Warning, "Song from URL is not available anymore"},
      {kStreamTimedOut, Level::Warning, "Took too long to fetch song from URL"},
      {kStreamInterrupted, Level::Warning, "Stream from URL ended before song did"},
      {kStreamReplaced, Level::Warning, "Song unavailable, playing another upload"},
      {kUrlNotFound, Level::Warning, "Content not found in URL"},
      {kUrlUnavailable, Level::Warning, "Server is busy or temporarily unavailable"},
      {kUnknownError, Level::Critical,
       "Unknown error used for almost everything during development =)"},
  }};

  //! Find entry for the given error code
  static const Message& Find(Code id) {
    auto find_error = [&id](const Message& element) { return element.code == id; };

    auto error = std::find_if(kErrorMap.begin(), kErrorMap.end(), find_error);
    assert(error != kErrorMap.end());

    return *error;
  }

  /* ******************************************************************************************** */
 public:
  /**
   * @brief Get the error associated to the specific code
   *
   * @param code Error code
   * @return Message Error detail
   */
  static std::string_view GetMessage(Code id) { return Find(id).message; }

  /**
   * @brief Get how error must be presented to user
   *
   * @param id Error code
   * @return Level Error level
   */
  static Level GetLevel(Code id) { return Find(id).level; }
};

}  // namespace error
#endif  // INCLUDE_MODEL_APPLICATION_ERROR_H_