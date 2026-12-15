#pragma once

#include <string_view>

// State map, actions and data schema OpenGothic declares to the debug-hub. See docs/tech/debug-interface.md.
class DebugManifest final {
  public:
    static std::string_view json();
  };
