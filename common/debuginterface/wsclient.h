#pragma once

#include <cstdint>
#include <random>
#include <string>
#include <string_view>
#include <vector>

#include "wscodec.h"

// Minimal blocking WebSocket client (ws:// only, no TLS, no extensions) over POSIX sockets or Winsock.
class WsClient final {
  public:
    WsClient();
    ~WsClient();

    WsClient(const WsClient&)            = delete;
    WsClient& operator=(const WsClient&) = delete;

    bool connect(std::string_view host, uint16_t port, int timeoutMs);
    void close();
    bool isOpen() const;

    bool sendText(std::string_view text);
    // Waits up to timeoutMs for incoming data. Answers ping and close frames itself and appends text
    // messages to out. Returns false once the connection is gone.
    bool poll(int timeoutMs, std::vector<std::string>& out);

  private:
    bool sendFrame(WsCodec::Opcode op, std::string_view payload);
    bool sendAll(std::string_view data);
    bool handshake(std::string_view host, uint16_t port, int timeoutMs);
    void closeSocket();

    intptr_t     sock = -1;
    WsCodec      codec;
    std::mt19937 rng;
  };
