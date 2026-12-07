// controller_layouts.h - Community controller layouts from Steam (PublishedFile.QueryFiles).
// Steam Input's community layouts are Workshop items of app 241100 (Steam's controller configurations), file type
// 15 (controller bindings), each with the key-value tag app=<the game's app ID> and a tag naming the controller it
// was made for: controller_triton (Steam Controller, 2026), controller_ps5, controller_neptune (Steam Deck)...
// Their files are Steam's own controller_mappings VDF, which the title's Steam Input engine reads as they are.
// Copyright (c) 2026 Playden contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "steam/backend/cm_client.h"
#include "steam/session_store.h"

#include <atomic>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace playden::steam {

inline constexpr std::uint32_t kControllerConfigsApp = 241100;
inline constexpr std::uint32_t kControllerBindingsFileType = 15;  // k_PFI_MatchingFileType_ControllerBindings
inline constexpr std::uint32_t kControllerLayoutsMax = 50;
inline constexpr std::size_t kControllerLayoutTitleBytes = 96;
inline constexpr std::size_t kControllerLayoutMaxBytes = 1u << 20;

struct CommunityLayout {
  std::uint64_t id = 0;
  std::string title;  // sanitised (SanitiseWorkshopText)
  std::uint32_t votes_up = 0, votes_down = 0;
  std::uint64_t file_size = 0;
  std::string file_url;
  std::uint32_t time_updated = 0;
};

// The request for the top `count` public layouts of `app_id` made for `controller_tag`, ranked by votes.
std::vector<std::uint8_t> ControllerLayoutsRequest(std::uint32_t app_id, std::string_view controller_tag,
                                                   std::uint32_t count);
// The reply's layouts that can be used: public, not banned, with a file. nullopt when the reply is damaged.
std::optional<std::vector<CommunityLayout>> ParseControllerLayouts(const std::vector<std::uint8_t>& reply,
                                                                   std::uint32_t* total = nullptr);

struct ControllerLayouts {
  CmError error = CmError::kProtocol;
  int eresult = 0;
  std::uint32_t total = 0;
  std::vector<CommunityLayout> layouts;
  bool ok() const { return error == CmError::kNone; }
};
ControllerLayouts FetchControllerLayouts(CmClient& client, const StoredSession& session, std::uint32_t app_id,
                                         std::string_view controller_tag, std::uint32_t count,
                                         const std::atomic<bool>& cancel);

}  // namespace playden::steam
