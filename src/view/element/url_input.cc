#include "view/element/url_input.h"

#include <cctype>
#include <iomanip>

#include "util/formatter.h"
#include "util/logger.h"
#include "view/base/keybinding.h"
#include "view/element/style.h"
#include "view/element/util.h"

namespace interface {

UrlInput::UrlInput(const std::string& label, const std::string& success, const Callback& on_submit)
    : label_{label},
      success_{success},
      on_submit_{on_submit},
      input_{[](const std::string& character) {
        // Besides URLs, it also takes any other text to search (e.g. "Sigur Rós"), but no control
        // characters
        return character.size() > 1 ||
               (!character.empty() && std::isprint(static_cast<unsigned char>(character[0])));
      }} {}

/* ********************************************************************************************** */

ftxui::Element UrlInput::Render() {
  using Keybind = keybinding::Navigation;

  // Hints are split in multiple lines to fit even on smaller terminals
  auto hint = ftxui::vbox({
                  ftxui::text(util::EventToString(Keybind::Return) + ": " +
                              (action_again_.empty() ? action_ : action_again_)),
                  ftxui::text(util::EventToString(Keybind::Escape) + ": clear"),
              }) |
              ftxui::color(GetTheme().dialog.hint) | ftxui::dim;

  ftxui::Element feedback = ftxui::text("");

  if (feedback_.has_value()) {
    switch (feedback_->status) {
      case Result::Status::Accepted:
        feedback = ftxui::text("✓ " + feedback_->message) |
                   ftxui::color(GetTheme().dialog.success) | ftxui::bold;
        break;
      case Result::Status::Rejected:
        feedback = ftxui::text("✗ " + feedback_->message) | ftxui::color(GetTheme().dialog.error) |
                   ftxui::bold;
        break;
      case Result::Status::Pending: {
        const auto spinner = spinner_frame(std::chrono::steady_clock::now() - pending_since_);
        feedback = ftxui::text(std::string{spinner} + " " + feedback_->message) |
                   ftxui::color(GetTheme().dialog.hint);
      } break;
    }
  }

  auto padding = ftxui::text(std::string(kPadding, ' '));

  auto content = ftxui::vbox({
      ftxui::text(""),
      ftxui::text(label_) | ftxui::color(GetTheme().dialog.label),
      ftxui::text(""),
      input_.Render(max_columns_ - 2 * kPadding, IsFocused()),
      ftxui::text(""),
      hint,
      ftxui::text(""),
      feedback,
  });

  return ftxui::hbox({padding, content | ftxui::xflex, padding}) | ftxui::reflect(Box());
}

/* ********************************************************************************************** */

bool UrlInput::OnEvent(const ftxui::Event& event) {
  using Keybind = keybinding::Navigation;

  if (event == Keybind::Return) {
    Submit();
    return true;
  }

  // Clear input, or let owner handle it (e.g. to close dialog) when there is nothing to clear
  if (event == Keybind::Escape) {
    if (input_.IsEmpty() && !feedback_.has_value()) return false;

    Clear();
    return true;
  }

  // Every character belongs to the URL (none of them should trigger any other keybinding)
  const std::string previous = input_.GetText();

  if (input_.OnEvent(event)) {
    if (event.is_character()) feedback_.reset();

    // Another URL is not the one submitted before
    if (input_.GetText() != previous) action_again_.clear();
    return true;
  }

  return false;
}

/* ********************************************************************************************** */

void UrlInput::Clear() {
  input_.Clear();
  feedback_.reset();
  action_again_.clear();
}

/* ********************************************************************************************** */

/* ********************************************************************************************** */

void UrlInput::HandleClick(ftxui::Event& event) { input_.OnMouseEvent(event); }

/* ********************************************************************************************** */

void UrlInput::HandleDoubleClick(ftxui::Event& event) { HandleClick(event); }

/* ********************************************************************************************** */

void UrlInput::Submit() {
  if (input_.IsEmpty()) return;

  LOG("Submit URL=", std::quoted(input_.GetText()));
  SetResult(on_submit_(input_.GetText()));
}

/* ********************************************************************************************** */

void UrlInput::SetResult(const Result& result) {
  feedback_ = result;

  if (result.status == Result::Status::Pending) {
    pending_since_ = std::chrono::steady_clock::now();
    return;
  }

  action_again_ = result.again;

  // Rejected URL keeps text (so user can fix it), and so does pending one (so user can see what is
  // being handled) or one that can be submitted again
  if (result.status != Result::Status::Accepted) return;

  if (action_again_.empty()) input_.Clear();
  if (feedback_->message.empty()) feedback_->message = success_;
}

}  // namespace interface
