// SPDX-License-Identifier: GPL-3.0-or-later
#include "homebrew/steam_input_page.hpp"

extern "C" {
#include "homebrew/steam_input/pw_sc_overlay.h"
}

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#include <sys/stat.h>

namespace playden::homebrew {
namespace {

constexpr const char* kRoot = "/data/scinput";

std::vector<char> ReadFile(const std::string& path, std::size_t max) {
  std::vector<char> data;
  FILE* f = std::fopen(path.c_str(), "rb");
  if (!f) return data;
  data.resize(max);
  data.resize(std::fread(data.data(), 1, max, f));
  std::fclose(f);
  return data;
}

bool LoadLayout(const std::string& path, PwScConfig* into) {
  const auto text = ReadFile(path, 1u << 20);
  if (text.empty()) return false;
  static PwScConfig loaded;
  char error[96];
  if (pw_sc_config_load(&loaded, text.data(), text.size(), error, sizeof(error)) != 0) return false;
  *into = loaded;
  return true;
}

}  // namespace

struct SteamInputPage::State {
  PwScOverlay overlay{};
  PwScConfig config{};
  PwScConfig preview{};
  std::uint64_t preview_id = 0;
  bool preview_ok = false;
  PwScArt art{};
  std::vector<std::uint32_t> art_pixels[2];
  std::vector<std::uint32_t> pixels;
  std::string title_id;
  std::uint32_t steam_app = 0;
  bool drawn = false;

  std::string LayoutPath() const { return std::string(kRoot) + "/" + title_id + ".vdf"; }
  std::string CommunityDir() const {
    return std::string(kRoot) + "/community/" + std::to_string(steam_app) + "/controller_triton";
  }

  void LoadConfig() {
    if (LoadLayout(LayoutPath(), &config)) return;
    if (LoadLayout(std::string(kRoot) + "/default.vdf", &config)) return;
    const char* vdf = pw_sc_config_default_vdf();
    char error[96];
    pw_sc_config_load(&config, vdf, std::strlen(vdf), error, sizeof(error));
  }

  void LoadArt() {
    static const char* const names[2] = {"steam-front", "steam-back"};
    for (int k = 0; k < 2; k++) {
      if (art.side[k].pixels) continue;
      const auto raw = ReadFile(std::string(kRoot) + "/assets/" + names[k] + ".rgba", 4u << 20);
      if (raw.size() > 12 && !std::memcmp(raw.data(), "SCA1", 4)) {
        std::uint32_t wh[2];
        std::memcpy(wh, raw.data() + 4, 8);
        if (wh[0] <= 800 && wh[1] <= 600 && raw.size() >= 12 + std::size_t(wh[0]) * wh[1] * 4) {
          art_pixels[k].resize(std::size_t(wh[0]) * wh[1]);
          std::memcpy(art_pixels[k].data(), raw.data() + 12, art_pixels[k].size() * 4);
          art.side[k].pixels = art_pixels[k].data();
          art.side[k].w = int(wh[0]);
          art.side[k].h = int(wh[1]);
        }
      }
      FILE* f = std::fopen((std::string(kRoot) + "/assets/" + names[k] + ".txt").c_str(), "r");
      PwScArtSide& side = art.side[k];
      side.spots = 0;
      while (f && side.spots < PW_SC_ART_SPOTS &&
             std::fscanf(f, "%7s %d %d", side.spot[side.spots].id, &side.spot[side.spots].x, &side.spot[side.spots].y) == 3)
        side.spots++;
      if (f) std::fclose(f);
    }
  }

  void LoadCommunity() {
    overlay.community_count = 0;
    overlay.community_note[0] = 0;
    if (!steam_app) return;
    FILE* f = std::fopen((CommunityDir() + "/index.txt").c_str(), "rb");
    if (!f) {
      std::snprintf(overlay.community_note, sizeof(overlay.community_note),
                    "None downloaded yet: Playden fetches them a minute after it starts.");
      return;
    }
    char line[256];
    while (overlay.community_count < PW_SC_COMMUNITY_MAX && std::fgets(line, sizeof(line), f)) {
      PwScCommunityLayout& l = overlay.community[overlay.community_count];
      char* end = nullptr;
      const unsigned long long id = std::strtoull(line, &end, 10);
      if (!end || *end != '\t') continue;
      l.votes_up = std::uint32_t(std::strtoul(end + 1, &end, 10));
      if (!end || *end != '\t') continue;
      l.votes_down = std::uint32_t(std::strtoul(end + 1, &end, 10));
      if (!end || *end != '\t') continue;
      const char* title = end + 1;
      std::size_t k = 0;
      for (const unsigned char* c = reinterpret_cast<const unsigned char*>(title); *c && *c != '\n' && *c != '\r' &&
                                                                                    k < sizeof(l.title) - 1; c++) {
        if ((*c & 0xC0) == 0x80) continue;
        l.title[k++] = *c >= 32 && *c < 127 ? char(*c) : '?';
      }
      l.title[k] = 0;
      l.id = id;
      overlay.community_count++;
    }
    std::fclose(f);
  }

  bool LoadCommunityLayout(std::uint64_t id, PwScConfig* into) const {
    return LoadLayout(CommunityDir() + "/" + std::to_string(id) + ".vdf", into);
  }

  bool Save() {
    static char text[1 << 18];
    const std::size_t n = pw_sc_config_write(&config, text, sizeof(text));
    if (!n) return false;
    ::mkdir(kRoot, 0777);
    const std::string path = LayoutPath(), temp = path + ".tmp";
    FILE* f = std::fopen(temp.c_str(), "wb");
    if (!f) return false;
    const bool written = std::fwrite(text, 1, n, f) == n;
    if (std::fclose(f) != 0 || !written || ::chmod(temp.c_str(), 0666) != 0 || std::rename(temp.c_str(), path.c_str()) != 0) {
      std::remove(temp.c_str());
      return false;
    }
    return true;
  }
};

SteamInputPage::SteamInputPage() : state_(std::make_unique<State>()) {}
SteamInputPage::~SteamInputPage() = default;

SteamInputPage& SteamInputPage::Get() {
  static SteamInputPage page;
  return page;
}

int SteamInputPage::width() const { return PW_SC_OVERLAY_W; }
int SteamInputPage::height() const { return PW_SC_OVERLAY_H; }

void SteamInputPage::Open(const std::string& title_id, std::uint32_t steam_app, const std::string& game_name) {
  State& s = *state_;
  s.title_id = title_id;
  s.steam_app = steam_app;
  s.preview_id = 0;
  s.preview_ok = false;
  s.LoadConfig();
  s.LoadArt();
  pw_sc_overlay_init(&s.overlay, game_name.c_str());
  s.LoadCommunity();
  pw_sc_overlay_open(&s.overlay);
  s.overlay.art = &s.art;
  s.drawn = false;
  open_ = true;
}

bool SteamInputPage::Action(const std::string& a) {
  if (!open_) return false;
  State& s = *state_;
  int bit = -1;
  if (a == "up") bit = PW_SCI_DUP;
  else if (a == "down") bit = PW_SCI_DDOWN;
  else if (a == "left") bit = PW_SCI_DLEFT;
  else if (a == "right") bit = PW_SCI_DRIGHT;
  else if (a == "cross") bit = PW_SCI_A;
  else if (a == "circle") bit = PW_SCI_B;
  else if (a == "square") bit = PW_SCI_X;
  else if (a == "triangle") bit = PW_SCI_Y;
  else if (a == "l1") bit = PW_SCI_LB;
  else if (a == "r1") bit = PW_SCI_RB;
  else if (a == "options") bit = PW_SCI_MENU;
  if (bit < 0) return true;
  // One press and its release: the overlay acts on presses.
  PwScState state{};
  state.controls = 1u << bit;
  int result = pw_sc_overlay_tick(&s.overlay, &s.config, &state, 16000);
  state.controls = 0;
  if (!result) result = pw_sc_overlay_tick(&s.overlay, &s.config, &state, 16000);
  switch (result) {
    case PW_SC_OVERLAY_SAVE:
      if (s.Save()) {
        std::snprintf(s.overlay.status, sizeof(s.overlay.status), "Layout saved");
        s.overlay.changed = 0;
      } else {
        std::snprintf(s.overlay.status, sizeof(s.overlay.status), "Could not save the layout");
      }
      break;
    case PW_SC_OVERLAY_DISCARD:
      s.LoadConfig();
      s.overlay.changed = 0;
      std::snprintf(s.overlay.status, sizeof(s.overlay.status), "Changes discarded");
      break;
    case PW_SC_OVERLAY_COMMUNITY: {
      const char* name = "";
      for (int k = 0; k < s.overlay.community_count; k++)
        if (s.overlay.community[k].id == s.overlay.community_pick) name = s.overlay.community[k].title;
      if (s.LoadCommunityLayout(s.overlay.community_pick, &s.config)) {
        std::snprintf(s.overlay.status, sizeof(s.overlay.status), "Applied: %.40s", name);
        std::snprintf(s.config.title, sizeof(s.config.title), "%s", name);
        s.overlay.changed = 1;
        s.overlay.page = PW_SC_PAGE_HOME;
      } else {
        std::snprintf(s.overlay.status, sizeof(s.overlay.status), "That layout could not be read");
      }
      break;
    }
    case PW_SC_OVERLAY_CLOSE:
      open_ = false;
      break;
    default:
      break;
  }
  s.overlay.dirty = 1;
  return open_;
}

const std::uint32_t* SteamInputPage::Pixels(bool* changed) {
  State& s = *state_;
  *changed = false;
  if (s.overlay.page == PW_SC_PAGE_PREVIEW && s.overlay.preview_want != s.preview_id) {
    s.preview_id = s.overlay.preview_want;
    s.preview_ok = s.LoadCommunityLayout(s.preview_id, &s.preview);
  }
  if (!s.drawn || s.overlay.dirty) {
    s.pixels.resize(std::size_t(PW_SC_OVERLAY_W) * PW_SC_OVERLAY_H);
    pw_sc_overlay_draw(&s.overlay, &s.config, s.preview_ok ? &s.preview : nullptr, &s.art, s.pixels.data(),
                       PW_SC_OVERLAY_W);
    s.overlay.dirty = 0;
    s.drawn = true;
    *changed = true;
  }
  return s.pixels.data();
}

}  // namespace playden::homebrew
