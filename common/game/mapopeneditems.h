#pragma once

#include <cstdint>
#include <exception>
#include <string>
#include <string_view>
#include <vector>

// Map items the hero has opened (used from the inventory) at least once (L15, D111 #5), per save: stored in the
// sidecar save_slot_<n>.ogmap (section "mapitems"). Upper-case item instance names such as ITWR_MAP_NEWWORLD_CITY;
// a monotonic set. No Tempest or game code (unit-tested in tests/debuginterface).
class MapOpenedItems final {
  public:
    static constexpr size_t MaxItems    = 256;
    static constexpr size_t MaxNameSize = 64;

    // upper-cases the name; false if it is invalid, already known or the set is full
    bool     add(std::string_view instance);
    bool     contains(std::string_view instance) const;
    auto     items() const -> const std::vector<std::string>& { return list; } // in the order they were opened
    size_t   count() const { return list.size(); }
    uint64_t revision() const { return rev; }
    void     clear();

    // instance names: letters, digits and '_', at most MaxNameSize characters
    static bool        isValidName(std::string_view instance);
    static std::string upper(std::string_view s);

    // u32 n, n x str instance
    template<class Stream>
    void save(Stream& fout) const {
      fout.write(uint32_t(list.size()));
      for(auto& i : list)
        fout.write(i);
      }

    // a damaged section keeps the items read so far
    template<class Stream>
    bool load(Stream& fin, std::string& error) {
      clear();
      try {
        uint32_t n = 0;
        fin.read(n);
        for(uint32_t i = 0; i < n; ++i) {
          std::string name;
          fin.read(name);
          add(name);
          }
        }
      catch(const std::exception& e) {
        error = e.what();
        return false;
        }
      return true;
      }

  private:
    std::vector<std::string> list;
    uint64_t                 rev = 0;
  };
