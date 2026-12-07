// steam_input_page.hpp - Steam Input's controller settings for a game, from its details page (Game actions >
// Steam Input…): the same pages, layout files and community layouts as the overlay in the game's title
// (prospero-win's src/pw_sc_overlay.c, copied in steam_input/), drawn into an RGBA picture the view shows full-screen.
// Layouts are /data/scinput/<title ID>.vdf; community ones come from steam/controller_layout_cache.h.
// Copyright (c) 2026 Playden contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <memory>
#include <string>

namespace playden::homebrew {

class SteamInputPage {
 public:
  static SteamInputPage& Get();
  // Opens the pages for a game: its title ID names its layout file, its Steam app its community layouts.
  void Open(const std::string& title_id, std::uint32_t steam_app, const std::string& game_name);
  bool open() const { return open_; }
  // One of Playden's logical actions ("up", "cross", "l1"...). Returns false once the pages closed.
  bool Action(const std::string& logical_action);
  // The picture, drawn again when something changed (*changed says so); width() x height() straight RGBA.
  const std::uint32_t* Pixels(bool* changed);
  int width() const;
  int height() const;
  ~SteamInputPage();

 private:
  SteamInputPage();
  struct State;
  std::unique_ptr<State> state_;
  bool open_ = false;
};

}  // namespace playden::homebrew
