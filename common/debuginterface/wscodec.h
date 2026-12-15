#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

// RFC 6455 building blocks for the debug-interface WebSocket client: handshake key, frame encoding and
// decoding with reassembly of fragmented messages. No sockets, no game code.
class WsCodec final {
  public:
    enum Opcode : uint8_t {
      Continuation = 0x0,
      Text         = 0x1,
      Binary       = 0x2,
      Close        = 0x8,
      Ping         = 0x9,
      Pong         = 0xA,
      };

    struct Message {
      Opcode      op = Text;
      std::string payload;
      };

    enum class Result : uint8_t {
      NeedMore,
      Message,
      Error,
      };

    static constexpr size_t MaxMessageSize = 16u * 1024u * 1024u;

    static auto        sha1(std::string_view data) -> std::array<uint8_t, 20>;
    static std::string base64(const uint8_t* data, size_t size);
    static std::string acceptKey(std::string_view secKey);

    // Encodes one frame. Clients must mask (mask!=nullptr), servers must not.
    static std::string encode(Opcode op, std::string_view payload, const uint8_t* mask, bool fin = true);

    void   push(const char* data, size_t size);
    // Returns the next complete message: data messages after reassembly, control frames as they arrive.
    Result next(Message& out);
    void   reset();

    std::string_view error() const { return err; }

  private:
    Result fail(std::string_view why);

    std::string buf;
    size_t      at = 0;
    std::string fragments;
    Opcode      fragmentOp = Text;
    bool        inFragment = false;
    std::string err;
  };
