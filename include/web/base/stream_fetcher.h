/**
 * \file
 * \brief Interface class for stream fetcher support
 */

#ifndef INCLUDE_WEB_BASE_STREAM_FETCHER_H_
#define INCLUDE_WEB_BASE_STREAM_FETCHER_H_

#include <string>
#include <vector>

#include "model/application_error.h"
#include "model/song.h"

namespace web {

/**
 * @brief Common interface to get streaming information from given URL
 */
class StreamFetcher {
 public:
  /**
   * @brief Construct a new StreamFetcher object
   */
  StreamFetcher() = default;

  /**
   * @brief Destroy the StreamFetcher object
   */
  virtual ~StreamFetcher() = default;

  /* ******************************************************************************************** */
  //! Public API

  /**
   * @brief Initialize internal structures for stream fetcher
   */
  virtual void Init() = 0;

  /**
   * @brief Finish and clean up all internal structures from stream fetcher
   */
  virtual void Finish() = 0;

  /**
   * @brief Extract streaming information from the given URL
   * @param song Song with a streaming URL, fetching operation will get the rest of the info (out)
   * @return Error code from operation
   */
  virtual error::Code ExtractInfo(model::Song& song) = 0;

  /**
   * @brief Forget any information kept from the given song, so it is fetched again by the next
   * call to extract it (e.g. when its streaming URL is not accepted anymore)
   * @param song Song with a streaming URL
   * @return true if the last information extracted for this song was not fetched at that moment
   * (it was the one kept from a previous call), otherwise false
   */
  virtual bool Forget(const model::Song& song) = 0;

  /**
   * @brief Search for other videos with the same song (from its artist and title), to be played
   * when the one from its URL is not available anymore
   * @param song Song with a streaming URL (which is never among the ones found)
   * @param urls URLs found, from the best match to the worst one (out)
   * @return Error code from operation (success even when nothing is found)
   */
  virtual error::Code FindAlternatives(const model::Song& song, std::vector<std::string>& urls) = 0;
};

}  // namespace web
#endif  // INCLUDE_WEB_BASE_STREAM_FETCHER_H_
