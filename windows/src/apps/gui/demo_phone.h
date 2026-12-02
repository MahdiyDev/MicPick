// Simulated phone for demo/test mode (--demo): speaks the real protocol over an in-memory link
// and streams a synthetic signal, so the full receiver path and UI can be exercised without
// a phone or Bluetooth. It is labelled "(simulated)" everywhere it appears.
#pragma once
#include <atomic>
#include <memory>

#include "../../transport/connection.h"

namespace micpick::gui {

void RunDemoPhone(std::unique_ptr<Connection> link, const std::atomic<bool>& quit);

}  // namespace micpick::gui
