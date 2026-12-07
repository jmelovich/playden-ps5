// SPDX-License-Identifier: GPL-3.0-or-later
#include "steam/controller_layout_cache.h"

#include "steam/backend/controller_layouts.h"
#include "steam/backend/http_client.h"

#include <cerrno>
#include <chrono>
#include <cstdio>
#include <ctime>

#include <sys/stat.h>
#include <unistd.h>

namespace playden::steam {
namespace {

constexpr auto kFirstDelay = std::chrono::seconds(30);  // after Playden starts: sign-in and the library come first
constexpr auto kPass = std::chrono::minutes(30);
constexpr std::time_t kFreshSeconds = 24 * 60 * 60;

bool MakeOpenDirectory(const std::string& path) {
  if (::mkdir(path.c_str(), 0777) != 0 && errno != EEXIST) return false;
  (void)::chmod(path.c_str(), 0777);
  return true;
}

bool WriteOpenFile(const std::string& path, const void* data, std::size_t size) {
  const std::string temp = path + ".tmp";
  FILE* file = std::fopen(temp.c_str(), "wb");
  if (!file) return false;
  const bool written = std::fwrite(data, 1, size, file) == size;
  const bool closed = std::fclose(file) == 0;
  if (!written || !closed || ::chmod(temp.c_str(), 0666) != 0 || std::rename(temp.c_str(), path.c_str()) != 0) {
    std::remove(temp.c_str());
    return false;
  }
  return true;
}

// When the game's layouts were last read in full, from the stamp file's time; 0 never.
std::time_t Stamped(const std::string& dir) {
  struct stat st {};
  return ::stat((dir + "/fetched").c_str(), &st) == 0 ? st.st_mtime : 0;
}

}  // namespace

ControllerLayoutCache::ControllerLayoutCache(CmClient& cm, SessionRepository& sessions, std::string ca_bundle,
                                             InstalledApps installed, std::string root, LogFn log)
    : cm_(cm), sessions_(sessions), ca_bundle_(std::move(ca_bundle)), installed_(std::move(installed)),
      root_(std::move(root)), log_(std::move(log)) {}

ControllerLayoutCache::~ControllerLayoutCache() {
  cancel_.store(true);
  wake_.notify_all();
  if (thread_.joinable()) thread_.join();
}

void ControllerLayoutCache::Start() {
  if (!thread_.joinable()) thread_ = std::thread([this] { Run(); });
}

void ControllerLayoutCache::Run() {
  std::unique_lock<std::mutex> lock(mutex_);
  if (wake_.wait_for(lock, kFirstDelay, [this] { return cancel_.load(); })) return;
  for (;;) {
    lock.unlock();
    const auto loaded = sessions_.Load();
    if (loaded.ok() && loaded.value()) {
      MakeOpenDirectory(root_);
      MakeOpenDirectory(root_ + "/community");
      for (const auto app : installed_()) {
        if (cancel_.load()) return;
        if (app == 0 || std::time(nullptr) - Stamped(root_ + "/community/" + std::to_string(app)) < kFreshSeconds)
          continue;
        (void)Refresh(app, *loaded.value());
      }
    }
    lock.lock();
    if (wake_.wait_for(lock, kPass, [this] { return cancel_.load(); })) return;
  }
}

bool ControllerLayoutCache::Refresh(std::uint32_t app, const StoredSession& session) {
  const std::string game_dir = root_ + "/community/" + std::to_string(app);
  if (!MakeOpenDirectory(game_dir)) return false;
  HttpClient http(ca_bundle_);
  bool complete = true;
  for (const char* controller : kCachedControllers) {
    const auto found = FetchControllerLayouts(cm_, session, app, controller, kCachedLayoutsPerController, cancel_);
    if (!found.ok()) {
      if (log_) log_("controller layouts app=" + std::to_string(app) + " controller=" + controller + " error=" +
                     CmErrorName(found.error) + " eresult=" + std::to_string(found.eresult));
      complete = false;
      continue;
    }
    const std::string dir = game_dir + "/" + controller;
    if (!MakeOpenDirectory(dir)) return false;
    std::string index;
    std::size_t downloaded = 0, failed = 0;
    for (const auto& layout : found.layouts) {
      if (cancel_.load()) return false;
      const std::string file = dir + "/" + std::to_string(layout.id) + ".vdf";
      struct stat st {};
      const bool current = ::stat(file.c_str(), &st) == 0 && st.st_mtime >= static_cast<std::time_t>(layout.time_updated) &&
                           static_cast<std::uint64_t>(st.st_size) == layout.file_size;
      if (!current) {
        HttpRequest request;
        request.url = layout.file_url;
        request.timeout_ms = 20'000;
        request.max_response_bytes = kControllerLayoutMaxBytes;
        const auto response = http.Perform(request, cancel_);
        if (!response.ok() || response.status_code != 200 || response.body.size() != layout.file_size) {
          ++failed;
          continue;
        }
        if (!WriteOpenFile(file, response.body.data(), response.body.size())) { ++failed; continue; }
        ++downloaded;
      }
      std::string title = layout.title;
      for (auto& c : title) if (c == '\t' || c == '\n' || c == '\r') c = ' ';
      index += std::to_string(layout.id) + "\t" + std::to_string(layout.votes_up) + "\t" +
               std::to_string(layout.votes_down) + "\t" + title + "\n";
    }
    if (!WriteOpenFile(dir + "/index.txt", index.data(), index.size())) complete = false;
    if (failed) complete = false;
    if (log_) log_("controller layouts app=" + std::to_string(app) + " controller=" + controller + " listed=" +
                   std::to_string(found.layouts.size()) + " total=" + std::to_string(found.total) + " downloaded=" +
                   std::to_string(downloaded) + " failed=" + std::to_string(failed));
  }
  if (complete) (void)WriteOpenFile(game_dir + "/fetched", "", 0);
  return complete;
}

}  // namespace playden::steam
