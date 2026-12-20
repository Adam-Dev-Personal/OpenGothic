#pragma once

#include <cstdint>
#include <cstring>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

// Byte stream with Serialize's write(...) / read(...) interface (little-endian, strings as u32 length + bytes),
// so the map stores' save() / load() templates write the same layout into the sidecar as into the save game.
class MapBytes final {
  public:
    MapBytes() = default;
    explicit MapBytes(std::string bytes) : buf(std::move(bytes)) {}

    const std::string& bytes() const { return buf; }
    std::string        take() { return std::move(buf); }
    bool               atEnd() const { return at >= buf.size(); }

    template<class... A>
    void write(const A&... a) { (put(a), ...); }
    template<class... A>
    void read(A&... a) { (get(a), ...); }

    void        writeRaw(std::string_view s) { raw(s.data(), s.size()); }
    std::string readRaw(size_t n) {
      if(n > buf.size() - at)
        throw std::runtime_error("unexpected end of data");
      std::string ret(buf.data() + at, n);
      at += n;
      return ret;
      }

  private:
    void raw(const void* p, size_t n) { buf.append(static_cast<const char*>(p), n); }
    void fetch(void* p, size_t n) {
      if(n > buf.size() - at || at > buf.size())
        throw std::runtime_error("unexpected end of data");
      std::memcpy(p, buf.data() + at, n);
      at += n;
      }

    void put(uint8_t v) { raw(&v, sizeof(v)); }
    void put(uint16_t v) { raw(&v, sizeof(v)); }
    void put(uint32_t v) { raw(&v, sizeof(v)); }
    void put(uint64_t v) { raw(&v, sizeof(v)); }
    void put(int32_t v) { raw(&v, sizeof(v)); }
    void put(int64_t v) { raw(&v, sizeof(v)); }
    void put(float v) { raw(&v, sizeof(v)); }
    void put(std::string_view s) {
      put(uint32_t(s.size()));
      raw(s.data(), s.size());
      }
    void put(const std::string& s) { put(std::string_view(s)); }
    void put(const char* s) { put(std::string_view(s)); }

    void get(uint8_t& v) { fetch(&v, sizeof(v)); }
    void get(uint16_t& v) { fetch(&v, sizeof(v)); }
    void get(uint32_t& v) { fetch(&v, sizeof(v)); }
    void get(uint64_t& v) { fetch(&v, sizeof(v)); }
    void get(int32_t& v) { fetch(&v, sizeof(v)); }
    void get(int64_t& v) { fetch(&v, sizeof(v)); }
    void get(float& v) { fetch(&v, sizeof(v)); }
    void get(std::string& s) {
      uint32_t n = 0;
      get(n);
      if(n > buf.size() - at)
        throw std::runtime_error("unexpected end of data");
      s.assign(buf.data() + at, n);
      at += n;
      }

    std::string buf;
    size_t      at = 0;
  };

// Container of the map sidecar files (L15-T2, D-024): save_slot_<n>.ogmap next to a save and
// playthrough_<id>.ogmap for the data shared by all saves of a playthrough. A header with its own CRC, then
// sections (id, version, flags, payload, CRC of the section). No Tempest or game code (unit-tested).
//   header:  "OGMAP\0\0\0" | u16 major | u16 minor | u32 flags | u32 sectionCount | u32 crc32(header so far)
//   section: str id | u16 version | u16 flags | u32 length | u32 crc32(id .. length, payload) | payload
class MapSidecar final {
  public:
    static constexpr uint16_t Major         = 1;
    static constexpr uint16_t Minor         = 0;
    static constexpr uint16_t KeepIfUnknown = 0x1; // section flag: a reader that does not know it copies it verbatim
    static constexpr size_t   MaxIdLength   = 16;
    static constexpr size_t   MaxSections   = 256;

    struct Section {
      std::string id;
      uint16_t    version = 1;
      uint16_t    flags   = KeepIfUnknown;
      std::string payload;
      };

    enum class Status : uint8_t {
      Ok,
      Missing,    // no file
      Unreadable, // bad magic, header CRC, truncated header
      NewerMajor, // written by a newer container major: not parsed, never overwritten in place
      };

    struct File {
      Status               status = Status::Missing;
      uint16_t             minor  = 0;
      std::vector<Section> sections;
      size_t               dropped = 0; // sections with a bad CRC or a truncated payload
      };

    static std::string encode(const std::vector<Section>& sections);
    static File        decode(std::string_view bytes);
    static const Section* find(const File& f, std::string_view id);

    static uint32_t crc32(std::string_view data);
    static uint64_t fnv1a64(std::string_view data);
    static const char* statusId(Status s);
  };
