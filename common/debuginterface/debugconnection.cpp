#include "debugconnection.h"

#include <algorithm>
#include <chrono>

#include "utils/workers.h"
#include "wsclient.h"

static constexpr int    BackoffMinMs = 500;
static constexpr int    BackoffMaxMs = 5000;
static constexpr int    PollMs       = 20;
static constexpr size_t MaxQueue     = 256;

DebugConnection::DebugConnection(std::string host, uint16_t port) : host(std::move(host)), port(port) {
  thread = std::thread([this]() { run(); });
  }

DebugConnection::~DebugConnection() {
  {
  std::lock_guard<std::mutex> guard(sync);
  stopRequested = true;
  }
  wake.notify_all();
  if(thread.joinable())
    thread.join();
  }

void DebugConnection::send(std::string msg) {
  queue(Outgoing{std::move(msg), nullptr});
  }

void DebugConnection::send(std::function<std::string()> make) {
  queue(Outgoing{{}, std::move(make)});
  }

void DebugConnection::queue(Outgoing&& o) {
  std::lock_guard<std::mutex> guard(sync);
  if(!online)
    return;
  // a stalled hub must not grow the queue forever; every message carries a full snapshot
  if(outbox.size() >= MaxQueue)
    outbox.erase(outbox.begin());
  outbox.push_back(std::move(o));
  }

void DebugConnection::poll(std::vector<Event>& out) {
  std::lock_guard<std::mutex> guard(sync);
  for(auto& e : inbox)
    out.push_back(std::move(e));
  inbox.clear();
  }

void DebugConnection::push(Event&& e) {
  std::lock_guard<std::mutex> guard(sync);
  if(inbox.size() >= MaxQueue)
    inbox.erase(inbox.begin());
  inbox.push_back(std::move(e));
  }

bool DebugConnection::waitFor(int ms) {
  std::unique_lock<std::mutex> guard(sync);
  wake.wait_for(guard, std::chrono::milliseconds(ms), [this]() { return stopRequested; });
  return !stopRequested;
  }

void DebugConnection::run() {
  Workers::setThreadName("Debug interface");

  int                      backoff = BackoffMinMs;
  std::vector<Outgoing>    pending;
  std::vector<std::string> received;
  while(true) {
    {
    std::lock_guard<std::mutex> guard(sync);
    if(stopRequested)
      return;
    }

    WsClient ws;
    if(!ws.connect(host, port, 1000)) {
      if(!waitFor(backoff))
        return;
      backoff = std::min(backoff * 2, BackoffMaxMs);
      continue;
      }
    backoff = BackoffMinMs;

    {
    std::lock_guard<std::mutex> guard(sync);
    online = true;
    outbox.clear();
    }
    push(Event{EventType::Connected, {}});

    bool alive = true;
    while(alive) {
      {
      std::lock_guard<std::mutex> guard(sync);
      if(stopRequested)
        break;
      pending.swap(outbox);
      }
      for(auto& m : pending) {
        if(m.make)
          m.text = m.make();
        if(!ws.sendText(m.text)) {
          alive = false;
          break;
          }
        }
      pending.clear();
      if(!alive || !ws.poll(PollMs, received))
        break;
      for(auto& m : received)
        push(Event{EventType::Text, std::move(m)});
      received.clear();
      }

    {
    std::lock_guard<std::mutex> guard(sync);
    online = false;
    outbox.clear();
    }
    push(Event{EventType::Disconnected, {}});
    ws.close();
    if(!waitFor(BackoffMinMs))
      return;
    }
  }
