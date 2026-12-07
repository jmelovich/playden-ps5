// steam_input_patcher.h - Gives every Playden game title the Steam Input build of its title shell and Vulkan
// driver (prospero-win's Steam Controller feed, Steam Input engine and ... overlay), without changing the runtime
// kit: the kit's identity stays, so nothing is republished.
//
// The rules are data, in /data/scinput/runtime/patch.txt, one per line:
//   <path in the title folder> <stock size> <stock sha256> <replacement file> <replacement size> <replacement sha256>
// A title's file is replaced only when it is exactly the stock file a rule names (a later kit's file, or one already
// replaced, is left alone), only from a replacement that matches its own digest, never in a running title or one
// written in the last minute, and the stock file is kept beside it as <file>.orig. Runs at start and every few
// minutes, so new installs, Repair and game updates are covered.
// Copyright (c) 2026 Playden contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace playden::steam {

struct SteamInputPatchRule {
  std::string path;  // relative to the title folder
  std::uint64_t stock_size = 0;
  std::string stock_sha256;
  std::string replacement;  // file name in the runtime folder
  std::uint64_t replacement_size = 0;
  std::string replacement_sha256;
};

// The rules in patch.txt's text; malformed lines are skipped.
std::vector<SteamInputPatchRule> ParseSteamInputPatchRules(const std::string& text);
// A file's SHA-256 (64 lowercase hex digits), or empty when it cannot be read.
std::string FileSha256(const std::string& path);

class SteamInputPatcher {
 public:
  using LogFn = std::function<void(const std::string&)>;
  // homebrew: the folder of the titles (/data/homebrew); runtime: the folder of patch.txt; prefix: the titles' ID
  // prefix (Playden's games, "FAKE78").
  SteamInputPatcher(std::string homebrew, std::string runtime, std::string prefix, LogFn log);
  ~SteamInputPatcher();
  void Start();
  // One pass over every title; returns how many files were replaced. Public for tests.
  int PatchAll();

 private:
  void Run();
  bool PatchFile(const std::string& title_dir, const SteamInputPatchRule& rule);
  std::string homebrew_, runtime_, prefix_;
  LogFn log_;
  std::atomic<bool> cancel_{false};
  std::mutex mutex_;
  std::condition_variable wake_;
  std::thread thread_;
};

}  // namespace playden::steam
