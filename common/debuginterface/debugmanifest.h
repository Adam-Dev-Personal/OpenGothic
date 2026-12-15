#pragma once

#include <string_view>

// State map, actions and data schema OpenGothic declares to the debug-hub. See docs/tech/debug-interface.md.
class DebugManifest final {
  public:
    // The full manifest, incl. flow steps of kind "clip" (debug hub 2.1 and later).
    static std::string_view json();
    // The same manifest with every flow "clip" step turned into a "screenshot" step. Sent in the hello, because
    // hubs before 2.1 reject flows with unknown step kinds; the review fields (scenario, description, checks) are
    // ignored there (D-017).
    static std::string_view compatJson();
    // true when a hub of this version (welcome.hub.version, "major.minor.patch") accepts "clip" flow steps.
    static bool hubSupportsClips(std::string_view hubVersion);
  };
