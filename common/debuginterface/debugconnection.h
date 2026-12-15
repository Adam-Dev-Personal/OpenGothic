#pragma once

#include <condition_variable>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

// Network thread of the debug interface: keeps a WebSocket connection to the debug-hub open,
// reconnects with backoff and exchanges text messages with the game thread through mutex-protected queues.
class DebugConnection final {
  public:
    DebugConnection(std::string host, uint16_t port);
    ~DebugConnection();

    enum class EventType : uint8_t {
      Connected,
      Disconnected,
      Text,
      };

    struct Event {
      EventType   type = EventType::Text;
      std::string text;
      };

    // Game thread: queue a message (dropped while offline) and take the received events.
    void send(std::string msg);
    // Queue a message that the network thread builds when it is its turn, e.g. an encoded screenshot.
    void send(std::function<std::string()> make);
    void poll(std::vector<Event>& out);

  private:
    struct Outgoing {
      std::string                  text;
      std::function<std::string()> make;
      };

    void run();
    void queue(Outgoing&& o);
    bool waitFor(int ms);
    void push(Event&& e);

    const std::string        host;
    const uint16_t           port = 0;

    std::mutex               sync;
    std::condition_variable  wake;
    bool                     stopRequested = false;
    bool                     online        = false;
    std::vector<Event>       inbox;
    std::vector<Outgoing>    outbox;
    std::thread              thread;
  };
