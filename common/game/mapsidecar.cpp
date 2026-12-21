#include "mapsidecar.h"

#define MINIZ_NO_ZLIB_COMPATIBLE_NAMES // miniz would #define crc32, which clashes with MapSidecar::crc32
#include <miniz.h>

static const char magic[8] = {'O', 'G', 'M', 'A', 'P', 0, 0, 0};

uint32_t MapSidecar::crc32(std::string_view data) {
  return uint32_t(mz_crc32(MZ_CRC32_INIT, reinterpret_cast<const unsigned char*>(data.data()), data.size()));
  }

uint64_t MapSidecar::fnv1a64(std::string_view data) {
  uint64_t h = 14695981039346656037ull;
  for(char c : data) {
    h ^= uint64_t(uint8_t(c));
    h *= 1099511628211ull;
    }
  return h;
  }

const char* MapSidecar::statusId(Status s) {
  switch(s) {
    case Status::Ok:
      return "ok";
    case Status::Missing:
      return "missing";
    case Status::Unreadable:
      return "unreadable";
    case Status::NewerMajor:
      return "newer-major";
    }
  return "unreadable";
  }

// CRC of a section: its head (id, version, flags, length) and its payload, so a damaged id or version is caught
static uint32_t sectionCrc(const MapSidecar::Section& s) {
  MapBytes head;
  head.write(s.id, s.version, s.flags, uint32_t(s.payload.size()));
  auto crc = mz_crc32(MZ_CRC32_INIT, reinterpret_cast<const unsigned char*>(head.bytes().data()), head.bytes().size());
  crc      = mz_crc32(crc, reinterpret_cast<const unsigned char*>(s.payload.data()), s.payload.size());
  return uint32_t(crc);
  }

std::string MapSidecar::encode(const std::vector<Section>& sections) {
  MapBytes out;
  out.writeRaw(std::string_view(magic, sizeof(magic)));
  out.write(Major, Minor, uint32_t(0), uint32_t(sections.size()));
  out.write(crc32(out.bytes()));
  for(auto& s : sections) {
    out.write(s.id, s.version, s.flags, uint32_t(s.payload.size()), sectionCrc(s));
    out.writeRaw(s.payload);
    }
  return out.take();
  }

MapSidecar::File MapSidecar::decode(std::string_view bytes) {
  File f;
  if(bytes.empty()) {
    f.status = Status::Unreadable;
    return f;
    }
  const size_t headSize = sizeof(magic) + 2 + 2 + 4 + 4;
  if(bytes.size() < headSize + 4 || std::memcmp(bytes.data(), magic, sizeof(magic)) != 0) {
    f.status = Status::Unreadable;
    return f;
    }
  try {
    MapBytes in{std::string(bytes)};
    in.readRaw(sizeof(magic));
    uint16_t major = 0, minor = 0;
    uint32_t flags = 0, count = 0, crc = 0;
    in.read(major, minor, flags, count, crc);
    if(crc != crc32(bytes.substr(0, headSize))) {
      f.status = Status::Unreadable;
      return f;
      }
    if(major != Major) {
      f.status = major > Major ? Status::NewerMajor : Status::Unreadable;
      return f;
      }
    f.status = Status::Ok;
    f.minor  = minor;
    for(uint32_t i = 0; i < count && i < MaxSections; ++i) {
      Section  s;
      uint32_t length = 0, pcrc = 0;
      try {
        in.read(s.id, s.version, s.flags, length, pcrc);
        s.payload = in.readRaw(length);
        }
      catch(const std::exception&) {
        ++f.dropped; // truncated: everything after it is lost as well
        break;
        }
      if(sectionCrc(s) != pcrc || s.id.empty() || s.id.size() > MaxIdLength) {
        ++f.dropped;
        continue;
        }
      f.sections.push_back(std::move(s));
      }
    }
  catch(const std::exception&) {
    f.status = Status::Unreadable;
    f.sections.clear();
    }
  return f;
  }

const MapSidecar::Section* MapSidecar::find(const File& f, std::string_view id) {
  for(auto& s : f.sections)
    if(s.id == id)
      return &s;
  return nullptr;
  }
