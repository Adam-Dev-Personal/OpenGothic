#pragma once

#include <string>
#include <string_view>
#include <vector>

// JSON messages of the Warfish debug-interface protocol v2 (product side). No sockets, no game code.
class DebugProtocol final {
  public:
    static constexpr std::string_view Interface = "2";

    struct Product {
      std::string id;
      std::string name;
      std::string version;
      std::string build;
      std::string platform;
      std::string engine;
      };

    // params and data are raw JSON values
    struct Snapshot {
      std::string state;
      std::string params = "null";
      std::string data   = "null";
      };

    struct Command {
      std::string id = "null"; // raw JSON value, echoed back as is
      std::string kind;
      };

    struct Reply {
      bool        ok = false;
      std::string result = "null"; // raw JSON value
      std::string error;
      };

    static std::string hello(const Product& p, const std::vector<std::string>& capabilities, std::string_view manifest,
                             const Snapshot& s, const std::vector<std::string>& disabledActions);
    static std::string state(const Snapshot& s, const std::vector<std::string>& disabledActions);
    static std::string result(const Command& c, const Reply& r, const Snapshot& s,
                              const std::vector<std::string>& disabledActions);

    static bool  parseCommand(std::string_view text, Command& out);
    // Answers the command kinds T4a supports (ping); everything else is an error reply.
    static Reply execute(const Command& c);

    static auto  actionIds(std::string_view manifest) -> std::vector<std::string>;
    // The hub drops connections that send invalid UTF-8; game texts may use a legacy code page.
    static std::string validUtf8(std::string_view s);
  };
