// controller_layout_cache.h - Keeps the community controller layouts of the installed games on the console, for
// the Steam Input overlay in each game's title (prospero-win's src/pw_sc_overlay.c), which has no Steam session.
//
// For each installed Steam game, at most once a day, the most voted public layouts for each controller in
// kCachedControllers go to /data/scinput/community/<app>/<controller>/: <id>.vdf, Steam's own file, and index.txt,
// one line per layout, best first: "<id>\t<votes up>\t<votes down>\t<title>". The folders and files are open to
// everyone (0777/0666), as Playden's data is (#868), so the title reads them.
// Copyright (c) 2026 Playden contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "steam/backend/cm_client.h"
#include "steam/session_store.h"

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace playden::steam {

inline constexpr const char* kCachedControllers[] = {"controller_triton", "controller_ps5"};
inline constexpr std::uint32_t kCachedLayoutsPerController = 20;

class ControllerLayoutCache {
 public:
  using InstalledApps = std::function<std::vector<std::uint32_t>()>;
  using LogFn = std::function<void(const std::string&)>;
  ControllerLayoutCache(CmClient& cm, SessionRepository& sessions, std::string ca_bundle, InstalledApps installed,
                        std::string root, LogFn log);
  ~ControllerLayoutCache();
  void Start();

 private:
  void Run();
  bool Refresh(std::uint32_t app, const StoredSession& session);
  CmClient& cm_;
  SessionRepository& sessions_;
  std::string ca_bundle_;
  InstalledApps installed_;
  std::string root_;
  LogFn log_;
  std::atomic<bool> cancel_{false};
  std::mutex mutex_;
  std::condition_variable wake_;
  std::thread thread_;
};

}  // namespace playden::steam
