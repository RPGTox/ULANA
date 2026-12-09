// Fakes of IOverlay and IKeyboardSource for App tests.
#pragma once

#include <string>
#include <vector>

#include "core/input/keyboard.hpp"
#include "core/platform/overlay.hpp"

namespace ulana {

class FakeOverlay final : public IOverlay {
 public:
  void attach(WindowId t) override { attached = t; normal = false; }
  void detach() override { attached = 0; shown = false; }
  void show_normal_window() override { normal = true; attached = 0; }
  void set_visible(bool v) override { shown = v && (attached != 0 || normal); }
  bool visible() const override { return shown; }
  void set_model(const OverlayModel& m) override { model = m; ++models; }
  void set_click_through(bool c) override { click_through = c; }
  void request_focus() override { ++focus_requests; click_through = false; }
  void release_focus() override { ++focus_releases; click_through = true; }
  void update_geometry() override { ++geometry_updates; }
  WindowId window_id() const override { return 500; }

  WindowId attached = 0;
  bool normal = false;
  bool shown = false;
  bool click_through = true;
  OverlayModel model;
  int models = 0, focus_requests = 0, focus_releases = 0, geometry_updates = 0;
};

class FakeKeyboard final : public IKeyboardSource {
 public:
  void publish(const CaptureSnapshot& s) override { last = s; ++published; }
  std::string key_label(std::string_view code) override { return code == "KeyQ" ? "A" : std::string(code.substr(code.size() - 1)); }

  CaptureSnapshot last;
  int published = 0;
};

}  // namespace ulana
