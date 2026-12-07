// Host test of SteamInputPatcher with real files.
#include "steam/steam_input_patcher.h"
#include <cassert>
#include <cstdio>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
using namespace playden::steam;
static void put(const std::string& p, const std::string& s) { FILE* f = std::fopen(p.c_str(), "wb"); std::fwrite(s.data(), 1, s.size(), f); std::fclose(f); }
static std::string get(const std::string& p) { FILE* f = std::fopen(p.c_str(), "rb"); if (!f) return "<none>"; char b[256]; size_t n = std::fread(b, 1, sizeof b, f); std::fclose(f); return std::string(b, n); }
static void age(const std::string& p) { std::string cmd = "touch -d '2 hours ago' " + p; assert(system(cmd.c_str()) == 0); }
int main() {
  system("rm -rf /tmp/patcher-test/h /tmp/patcher-test/r");
  const std::string H = "/tmp/patcher-test/h", R = "/tmp/patcher-test/r";
  mkdir(H.c_str(), 0777); mkdir(R.c_str(), 0777);
  put(R + "/stock.bin", "STOCK"); put(R + "/new.bin", "STEAM-INPUT");
  const std::string ss = FileSha256(R + "/stock.bin"), ns = FileSha256(R + "/new.bin");
  assert(ss.size() == 64 && ns.size() == 64 && ss != ns);
  put(R + "/patch.txt", "# rules\nbin/eboot.bin 5 " + ss + " new.bin 11 " + ns + "\n../escape 5 " + ss + " new.bin 11 " + ns + "\n");
  assert(ParseSteamInputPatchRules(get(R + "/patch.txt")).size() == 1);    // the escaping rule is refused
  for (const char* t : {"FAKE78001", "FAKE78002", "FAKE78003", "OTHER0001"}) {
    mkdir((H + "/" + t).c_str(), 0777); mkdir((H + "/" + t + "/bin").c_str(), 0777);
  }
  put(H + "/FAKE78001/bin/eboot.bin", "STOCK");        // stock: replaced
  put(H + "/FAKE78002/bin/eboot.bin", "LATER");        // another kit's file: left alone
  put(H + "/FAKE78003/bin/eboot.bin", "STOCK");        // written just now: left for a later pass
  put(H + "/OTHER0001/bin/eboot.bin", "STOCK");        // not a Playden title
  age(H + "/FAKE78001"); age(H + "/FAKE78002"); age(H + "/OTHER0001");
  std::vector<std::string> log;
  SteamInputPatcher p(H, R, "FAKE78", [&](const std::string& l) { log.push_back(l); });
  assert(p.PatchAll() == 1);
  assert(get(H + "/FAKE78001/bin/eboot.bin") == "STEAM-INPUT" && get(H + "/FAKE78001/bin/eboot.bin.orig") == "STOCK");
  assert(get(H + "/FAKE78002/bin/eboot.bin") == "LATER" && get(H + "/FAKE78003/bin/eboot.bin") == "STOCK");
  assert(get(H + "/OTHER0001/bin/eboot.bin") == "STOCK" && log.size() == 1);
  // patched already: nothing more; once quiet, the recent one is done
  age(H + "/FAKE78001"); age(H + "/FAKE78003");
  assert(p.PatchAll() == 1 && get(H + "/FAKE78003/bin/eboot.bin") == "STEAM-INPUT");
  // Repair put the stock file back: done again, the kept stock file replaced
  put(H + "/FAKE78001/bin/eboot.bin", "STOCK"); age(H + "/FAKE78001");
  assert(p.PatchAll() == 1 && get(H + "/FAKE78001/bin/eboot.bin") == "STEAM-INPUT");
  // a damaged replacement is never used
  put(R + "/new.bin", "STEAM-INPUX"); put(H + "/FAKE78002/bin/eboot.bin", "STOCK"); age(H + "/FAKE78002");
  assert(p.PatchAll() == 0 && get(H + "/FAKE78002/bin/eboot.bin") == "STOCK");
  // right before Play: a title just written is done at once; another prefix is never touched
  put(R + "/new.bin", "STEAM-INPUT"); put(H + "/FAKE78002/bin/eboot.bin", "STOCK");
  assert(p.PatchTitle("FAKE78002") == 1 && get(H + "/FAKE78002/bin/eboot.bin") == "STEAM-INPUT");
  assert(p.PatchTitle("OTHER0001") == 0 && get(H + "/OTHER0001/bin/eboot.bin") == "STOCK");
  std::puts("steam_input_patcher ok");
}
