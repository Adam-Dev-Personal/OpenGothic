// Dumps the waypoints and vobs of a Gothic world (.ZEN inside the game's VDF archives) as TSV, for
// tools/dev/gen-map-zones.py. Dev tool only, not part of the game build. See docs/tech/map.md#zone-data.
//
// Build against an existing build's ZenKit (one file, a few seconds):
//   xcrun clang++ -std=c++20 -O1 -Ilib/ZenKit/include tools/dev/map-zones/dump-world.cpp \
//     build/lib/ZenKit/libzenkit.a build/lib/ZenKit/vendor/libsquish/libsquish.a -o /tmp/dump-world
// Run:
//   /tmp/dump-world NEWWORLD.ZEN newworld.tsv <gamedata>/Data/Worlds.vdf <gamedata>/Data/Worlds_Addon.vdf
//   /tmp/dump-world --texture MAP_NEWWORLD-C.TEX map_newworld.pam <gamedata>/Data/Textures*.vdf
// The second form writes a compiled texture as an RGBA PAM image (for the preview of gen-map-zones.py).
//
// Output lines:
//   W <name> <x> <y> <z>                                     a waypoint of the way net
//   V <type> <vob name> <preset> <x> <y> <z> <bbox min x y z> <bbox max x y z> <visual>   a vob
#include <zenkit/Texture.hh>
#include <zenkit/Vfs.hh>
#include <zenkit/World.hh>
#include <zenkit/vobs/VirtualObject.hh>
#include <zenkit/world/WayNet.hh>

#include <cstdio>
#include <cstring>
#include <memory>
#include <vector>

static void dumpVobs(FILE* f, const std::vector<std::shared_ptr<zenkit::VirtualObject>>& list) {
  for(auto& v : list) {
    if(!v)
      continue;
    auto& b = v->bbox;
    std::fprintf(f, "V\t%d\t%s\t%s\t%.0f\t%.0f\t%.0f\t%.0f\t%.0f\t%.0f\t%.0f\t%.0f\t%.0f\t%s\n", int(v->type),
                 v->vob_name.c_str(), v->preset_name.c_str(), v->position.x, v->position.y, v->position.z, b.min.x,
                 b.min.y, b.min.z, b.max.x, b.max.y, b.max.z, v->visual ? v->visual->name.c_str() : "");
    dumpVobs(f, v->children);
    }
  }

static int dumpTexture(const zenkit::Vfs& vfs, const char* name, const char* out) {
  auto node = vfs.find(name);
  if(node == nullptr) {
    std::fprintf(stderr, "%s not found in the archives\n", name);
    return 1;
    }
  auto            rd = node->open_read();
  zenkit::Texture tex;
  tex.load(rd.get());
  const auto px = tex.as_rgba8(0);
  FILE*      f  = std::fopen(out, "wb");
  if(f == nullptr)
    return 1;
  std::fprintf(f, "P7\nWIDTH %u\nHEIGHT %u\nDEPTH 4\nMAXVAL 255\nTUPLTYPE RGB_ALPHA\nENDHDR\n", tex.mipmap_width(0),
               tex.mipmap_height(0));
  std::fwrite(px.data(), 1, px.size(), f);
  std::fclose(f);
  return 0;
  }

int main(int argc, char** argv) {
  const bool texture = argc > 1 && std::strcmp(argv[1], "--texture") == 0;
  const int  first   = texture ? 2 : 1;
  if(argc < first + 3) {
    std::fprintf(stderr, "usage: %s [--texture] <WORLD.ZEN | NAME-C.TEX> <out> <archive.vdf>...\n", argv[0]);
    return 2;
    }
  zenkit::Vfs vfs;
  for(int i = first + 2; i < argc; ++i)
    vfs.mount_disk(argv[i]);
  if(texture)
    return dumpTexture(vfs, argv[first], argv[first + 1]);
  auto node = vfs.find(argv[1]);
  if(node == nullptr) {
    std::fprintf(stderr, "%s not found in the archives\n", argv[1]);
    return 1;
    }
  auto          rd = node->open_read();
  zenkit::World world;
  world.load(rd.get(), zenkit::GameVersion::GOTHIC_2);

  FILE* f = std::fopen(argv[2], "w");
  if(f == nullptr)
    return 1;
  if(world.way_net)
    for(auto& p : world.way_net->points)
      std::fprintf(f, "W\t%s\t%.0f\t%.0f\t%.0f\n", p->name.c_str(), p->position.x, p->position.y, p->position.z);
  dumpVobs(f, world.world_vobs);
  std::fclose(f);
  return 0;
  }
