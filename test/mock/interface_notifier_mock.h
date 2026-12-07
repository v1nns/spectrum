/**
 * \file
 * \brief  Mock class for Playback API
 */

#ifndef INCLUDE_TEST_INTERFACE_NOTIFIER_MOCK_H_
#define INCLUDE_TEST_INTERFACE_NOTIFIER_MOCK_H_

#include <gmock/gmock-function-mocker.h>

#include "view/base/notifier.h"

namespace {

class InterfaceNotifierMock final : public interface::Notifier {
 public:
  MOCK_METHOD(void, ClearSongInformation, (bool), (override));
  MOCK_METHOD(void, NotifySongInformation, (const model::Song&), (override));
  MOCK_METHOD(void, NotifySongState, (const model::Song::CurrentInformation&), (override));
  MOCK_METHOD(void, NotifySongSeek, (), (override));
  MOCK_METHOD(void, NotifyStreamWait, (bool), (override));
  MOCK_METHOD(void, SendAudioRaw, (const int16_t*, int), (override));
  MOCK_METHOD(void, NotifyError, (error::Code, const std::string&), (override));
  MOCK_METHOD(void, NotifyAudioOutput, (const model::AudioOutput&), (override));
  MOCK_METHOD(void, NotifyStreamUsage, (uint64_t), (override));
  MOCK_METHOD(void, NotifySongReplaced, (const model::UrlReplacement&), (override));
};

}  // namespace
#endif  // INCLUDE_TEST_INTERFACE_NOTIFIER_MOCK_H_
