// SPDX-License-Identifier: GPL-3.0-or-later
#include "steam/backend/controller_layouts.h"

#include "steam/backend/proto_wire.h"
#include "steam/backend/workshop_client.h"

#include <algorithm>
#include <cstring>

namespace playden::steam {
namespace {

constexpr char kMethod[] = "PublishedFile.QueryFiles#1";
constexpr std::size_t kMaximumReplyBytes = 4u << 20;
constexpr std::size_t kMaximumUrlBytes = 2048;
constexpr std::uint32_t kDeadlineMs = 30'000;

proto::DecodeLimits ReplyLimits() {
  proto::DecodeLimits limits;
  limits.max_message_bytes = kMaximumReplyBytes;
  limits.max_length_delimited_bytes = kMaximumReplyBytes;
  limits.max_fields = 8192;
  return limits;
}

std::string Text(const proto::Field& field, std::size_t max_bytes) {
  const std::size_t read = std::min<std::size_t>(field.size, 64u << 10);
  return SanitiseWorkshopText(std::string_view(reinterpret_cast<const char*>(field.data), read), max_bytes);
}

// The key and value of a KVTag (fields 1 and 2).
bool KeyValue(proto::Reader& outer, const proto::Field& field, std::string* key, std::string* value) {
  proto::Reader reader;
  if (!outer.Submessage(field, &reader)) return false;
  proto::Field part;
  while (reader.Next(&part)) {
    if (part.wire_type != proto::WireType::kLengthDelimited) continue;
    if (part.number == 1) *key = Text(part, 64);
    if (part.number == 2) *value = Text(part, 64);
  }
  return reader.ok();
}

}  // namespace

std::vector<std::uint8_t> ControllerLayoutsRequest(std::uint32_t app_id, std::string_view controller_tag,
                                                   std::uint32_t count) {
  proto::Writer request;
  request.AddVarint(1, 0);  // k_PublishedFileQueryType_RankedByVote
  request.AddVarint(2, 1);  // page
  request.AddVarint(3, std::min(count, kControllerLayoutsMax));
  request.AddVarint(5, kControllerConfigsApp);
  request.AddString(6, std::string(controller_tag));
  request.AddVarint(12, kControllerBindingsFileType);
  request.AddVarint(17, 1);  // return_vote_data
  request.AddVarint(19, 1);  // return_kv_tags (visibility, app)
  request.AddVarint(37, 1);  // return_details
  proto::Writer kv;
  kv.AddString(1, "app");
  kv.AddString(2, std::to_string(app_id));
  request.AddBytes(34, kv.bytes());  // required_kv_tags
  return request.bytes();
}

std::optional<std::vector<CommunityLayout>> ParseControllerLayouts(const std::vector<std::uint8_t>& reply,
                                                                   std::uint32_t* total) {
  if (reply.size() > kMaximumReplyBytes) return std::nullopt;
  std::vector<CommunityLayout> layouts;
  proto::Reader top(reply, ReplyLimits());
  proto::Field field;
  while (top.Next(&field)) {
    if (field.number == 1 && field.wire_type == proto::WireType::kVarint && total)
      *total = field.value > UINT32_MAX ? UINT32_MAX : static_cast<std::uint32_t>(field.value);
    if (field.number != 2 || field.wire_type != proto::WireType::kLengthDelimited) continue;
    proto::Reader details;
    if (!top.Submessage(field, &details)) return std::nullopt;
    CommunityLayout layout;
    std::uint64_t result = 1, visibility = 0;
    bool banned = false, kv_public = false, kv_private = false, has_kv_visibility = false;
    proto::Field part;
    while (details.Next(&part)) {
      const bool varint = part.wire_type == proto::WireType::kVarint;
      const bool bytes = part.wire_type == proto::WireType::kLengthDelimited;
      switch (part.number) {
        case 1: if (varint) result = part.value; break;
        case 2: if (varint) layout.id = part.value; break;
        case 8: if (varint) layout.file_size = part.value; break;
        case 10: if (bytes && part.size <= kMaximumUrlBytes) layout.file_url = Text(part, kMaximumUrlBytes); break;
        case 16: if (bytes) layout.title = Text(part, kControllerLayoutTitleBytes); break;
        case 20: if (varint) layout.time_updated = static_cast<std::uint32_t>(part.value); break;
        case 21: if (varint) visibility = part.value; break;
        case 28: if (varint) banned = part.value != 0; break;
        case 54:
          if (bytes) {
            std::string key, value;
            if (!KeyValue(details, part, &key, &value)) return std::nullopt;
            if (key == "visibility") {
              has_kv_visibility = true;
              kv_public = value == "public";
              kv_private = !kv_public;
            }
          }
          break;
        case 55:
          if (bytes) {
            proto::Reader votes;
            if (!details.Submessage(part, &votes)) return std::nullopt;
            proto::Field vote;
            while (votes.Next(&vote)) {
              if (vote.wire_type != proto::WireType::kVarint) continue;
              if (vote.number == 2) layout.votes_up = static_cast<std::uint32_t>(vote.value);
              if (vote.number == 3) layout.votes_down = static_cast<std::uint32_t>(vote.value);
            }
          }
          break;
        default: break;
      }
    }
    if (!details.ok()) continue;
    // A layout its author kept to themselves says so in its key-value tags even when the Workshop lists it.
    const bool shared = has_kv_visibility ? kv_public && !kv_private : visibility == 0;
    if (result != 1 || banned || !shared || layout.id == 0 || layout.file_url.empty() || layout.file_size == 0 ||
        layout.file_size > kControllerLayoutMaxBytes)
      continue;
    if (layout.title.empty()) layout.title = "Untitled";
    layouts.push_back(std::move(layout));
  }
  if (!top.ok()) return std::nullopt;
  return layouts;
}

ControllerLayouts FetchControllerLayouts(CmClient& client, const StoredSession& session, std::uint32_t app_id,
                                         std::string_view controller_tag, std::uint32_t count,
                                         const std::atomic<bool>& cancel) {
  ControllerLayouts out;
  out.error = client.WithServiceSession(session, kDeadlineMs, cancel,
                                        [&](const CmClient::ServiceCall& call, std::uint64_t) {
    std::vector<std::uint8_t> reply;
    const auto called = call(kMethod, ControllerLayoutsRequest(app_id, controller_tag, count), &reply, &out.eresult);
    if (called != CmError::kNone) return called;
    auto layouts = ParseControllerLayouts(reply, &out.total);
    if (!layouts) return CmError::kProtocol;
    out.layouts = std::move(*layouts);
    return CmError::kNone;
  });
  if (!out.ok()) out.layouts.clear();
  return out;
}

}  // namespace playden::steam
