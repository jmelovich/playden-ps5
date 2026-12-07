// SPDX-License-Identifier: GPL-3.0-or-later
#include "steam/steam_input_patcher.h"

#include "gog/hash.h"

#include <chrono>
#include <cstdio>
#include <ctime>

#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>

namespace playden::steam {
namespace {

constexpr auto kFirstDelay = std::chrono::seconds(20);
constexpr std::time_t kQuietSeconds = 60;  // a title Playden wrote this recently may still be being published

bool Hex64(const std::string& text) {
  if (text.size() != 64) return false;
  for (const char c : text)
    if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return false;
  return true;
}

bool Size(const std::string& path, std::uint64_t* size) {
  struct stat st {};
  if (::stat(path.c_str(), &st) != 0 || !S_ISREG(st.st_mode)) return false;
  *size = static_cast<std::uint64_t>(st.st_size);
  return true;
}

// The newest change in a title's top folder and its sce_sys: a title being published is written there.
std::time_t NewestChange(const std::string& dir) {
  std::time_t newest = 0;
  for (const std::string& folder : {dir, dir + "/sce_sys"}) {
    struct stat st {};
    if (::stat(folder.c_str(), &st) == 0 && st.st_mtime > newest) newest = st.st_mtime;
  }
  return newest;
}

bool CopyFile(const std::string& from, const std::string& to, std::uint64_t size) {
  FILE* in = std::fopen(from.c_str(), "rb");
  if (!in) return false;
  FILE* out = std::fopen(to.c_str(), "wb");
  if (!out) { std::fclose(in); return false; }
  std::vector<char> buffer(1u << 20);
  std::uint64_t copied = 0;
  bool ok = true;
  for (;;) {
    const std::size_t got = std::fread(buffer.data(), 1, buffer.size(), in);
    if (!got) break;
    if (std::fwrite(buffer.data(), 1, got, out) != got) { ok = false; break; }
    copied += got;
  }
  ok = ok && !std::ferror(in);
  std::fclose(in);
  ok = std::fflush(out) == 0 && ::fsync(fileno(out)) == 0 && ok;
  ok = std::fclose(out) == 0 && ok;
  if (!ok || copied != size || ::chmod(to.c_str(), 0755) != 0) {
    std::remove(to.c_str());
    return false;
  }
  return true;
}

}  // namespace

std::vector<SteamInputPatchRule> ParseSteamInputPatchRules(const std::string& text) {
  // stdio only: the console's C library has no locale support for streams.
  std::vector<SteamInputPatchRule> rules;
  std::size_t at = 0;
  while (at < text.size()) {
    std::size_t end = text.find('\n', at);
    if (end == std::string::npos) end = text.size();
    const std::string line = text.substr(at, end - at);
    at = end + 1;
    if (line.empty() || line[0] == '#' || line.size() > 1024) continue;
    char path[512], stock[80], replacement[256], fresh[80], extra[2];
    unsigned long long stock_size = 0, replacement_size = 0;
    if (std::sscanf(line.c_str(), "%511s %llu %79s %255s %llu %79s %1s", path, &stock_size, stock, replacement,
                    &replacement_size, fresh, extra) != 6)
      continue;
    SteamInputPatchRule rule{path, stock_size, stock, replacement, replacement_size, fresh};
    // Plain relative paths only: never out of the title folder or the runtime folder.
    const bool plain_path = rule.path.find("..") == std::string::npos && rule.path[0] != '/';
    const bool plain_name = rule.replacement.find('/') == std::string::npos && rule.replacement.find("..") == std::string::npos;
    if (plain_path && plain_name && Hex64(rule.stock_sha256) && Hex64(rule.replacement_sha256) && rule.stock_size &&
        rule.replacement_size)
      rules.push_back(std::move(rule));
  }
  return rules;
}

std::string FileSha256(const std::string& path) {
  FILE* file = std::fopen(path.c_str(), "rb");
  if (!file) return {};
  gog::Sha256 hash;
  std::vector<char> buffer(1u << 20);
  for (;;) {
    const std::size_t got = std::fread(buffer.data(), 1, buffer.size(), file);
    if (!got) break;
    hash.Update(buffer.data(), got);
  }
  const bool ok = !std::ferror(file);
  std::fclose(file);
  return ok ? hash.FinalHex() : std::string();
}

SteamInputPatcher::SteamInputPatcher(std::string homebrew, std::string runtime, std::string prefix, LogFn log)
    : homebrew_(std::move(homebrew)), runtime_(std::move(runtime)), prefix_(std::move(prefix)), log_(std::move(log)) {}

SteamInputPatcher::~SteamInputPatcher() {
  cancel_.store(true);
  wake_.notify_all();
  if (thread_.joinable()) thread_.join();
}

void SteamInputPatcher::Start() {
  if (!thread_.joinable()) thread_ = std::thread([this] { Run(); });
}

void SteamInputPatcher::Run() {
  std::unique_lock<std::mutex> lock(mutex_);
  if (wake_.wait_for(lock, kFirstDelay, [this] { return cancel_.load(); })) return;
  lock.unlock();
  (void)PatchAll();
}

bool SteamInputPatcher::PatchFile(const std::string& title_dir, const SteamInputPatchRule& rule) {
  const std::string target = title_dir + "/" + rule.path;
  std::uint64_t size = 0;
  // Only the exact stock file: a cheap size check first, the digest only when it could be it.
  if (!Size(target, &size) || size != rule.stock_size || FileSha256(target) != rule.stock_sha256) return false;
  const std::string staged = target + ".new", kept = target + ".orig";
  if (!CopyFile(runtime_ + "/" + rule.replacement, staged, rule.replacement_size)) return false;
  if (FileSha256(staged) != rule.replacement_sha256) { std::remove(staged.c_str()); return false; }
  // The stock file stays beside it; a later stock copy (after Repair) replaces the kept one.
  std::remove(kept.c_str());
  if (std::rename(target.c_str(), kept.c_str()) != 0) { std::remove(staged.c_str()); return false; }
  if (std::rename(staged.c_str(), target.c_str()) != 0) {
    (void)std::rename(kept.c_str(), target.c_str());
    std::remove(staged.c_str());
    return false;
  }
  return true;
}

int SteamInputPatcher::PatchAll() {
  DIR* dir = ::opendir(homebrew_.c_str());
  if (!dir) return 0;
  std::vector<std::string> titles;
  while (const dirent* entry = ::readdir(dir)) {
    const std::string name = entry->d_name;
    if (name.size() == 9 && name.rfind(prefix_, 0) == 0) titles.push_back(name);
  }
  ::closedir(dir);
  return PatchTitles(titles, false);
}

int SteamInputPatcher::PatchTitle(const std::string& title_id) {
  if (title_id.size() != 9 || title_id.rfind(prefix_, 0) != 0) return 0;
  return PatchTitles({title_id}, true);
}

int SteamInputPatcher::PatchTitles(const std::vector<std::string>& titles, bool launching) {
  std::lock_guard<std::mutex> passes(pass_mutex_);
  FILE* file = std::fopen((runtime_ + "/patch.txt").c_str(), "rb");
  if (!file) return 0;
  std::string text;
  char chunk[4096];
  std::size_t got;
  while ((got = std::fread(chunk, 1, sizeof(chunk), file)) > 0 && text.size() < (64u << 10)) text.append(chunk, got);
  std::fclose(file);
  const auto rules = ParseSteamInputPatchRules(text);
  if (rules.empty()) return 0;
  // Each replacement checked once a pass: a damaged or partly uploaded one is never used.
  std::vector<bool> usable;
  for (const auto& rule : rules) {
    std::uint64_t size = 0;
    const std::string path = runtime_ + "/" + rule.replacement;
    usable.push_back(Size(path, &size) && size == rule.replacement_size && FileSha256(path) == rule.replacement_sha256);
  }
  int patched = 0;
  for (const auto& title : titles) {
    if (cancel_.load()) break;
    const std::string title_dir = homebrew_ + "/" + title;
    struct stat st {};
    // A running title's files cannot be replaced; it is done on a later pass.
    if (::stat(("/mnt/sandbox/" + title + "_000").c_str(), &st) == 0) continue;
    // In the start-up pass, a title Playden may still be publishing waits for its launch.
    if (!launching && std::time(nullptr) - NewestChange(title_dir) < kQuietSeconds) continue;
    for (std::size_t i = 0; i < rules.size(); i++) {
      if (!usable[i]) continue;
      if (PatchFile(title_dir, rules[i])) {
        ++patched;
        if (log_) log_("steam input patched title=" + title + " file=" + rules[i].path);
      }
    }
  }
  return patched;
}

}  // namespace playden::steam
