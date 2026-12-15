#include "wsclient.h"

#include <chrono>
#include <cctype>
#include <mutex>

#if defined(_WIN32)
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <cerrno>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>
#endif

#if defined(_WIN32)
using SocketHandle = SOCKET;

static bool initSockets() {
  static bool           ok = false;
  static std::once_flag once;
  std::call_once(once, []() {
    WSADATA data = {};
    ok           = WSAStartup(MAKEWORD(2, 2), &data) == 0;
  });
  return ok;
  }

static void closeHandle(SocketHandle s) {
  closesocket(s);
  }

static bool setBlocking(SocketHandle s, bool b) {
  u_long mode = b ? 0 : 1;
  return ioctlsocket(s, FIONBIO, &mode) == 0;
  }

static bool wouldBlock() {
  const int e = WSAGetLastError();
  return e == WSAEWOULDBLOCK || e == WSAEINPROGRESS;
  }

static int pollOne(SocketHandle s, short events, int timeoutMs) {
  WSAPOLLFD fd = {};
  fd.fd     = s;
  fd.events = events;
  return WSAPoll(&fd, 1, timeoutMs);
  }

static void setSendTimeout(SocketHandle s, int ms) {
  DWORD tv = DWORD(ms);
  setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<const char*>(&tv), sizeof(tv));
  }

static int sendBytes(SocketHandle s, const char* data, size_t size) {
  return ::send(s, data, int(size), 0);
  }

static int recvBytes(SocketHandle s, char* data, size_t size) {
  return ::recv(s, data, int(size), 0);
  }
#else
using SocketHandle = int;

static bool initSockets() {
  return true;
  }

static void closeHandle(SocketHandle s) {
  ::close(s);
  }

static bool setBlocking(SocketHandle s, bool b) {
  const int flags = fcntl(s, F_GETFL, 0);
  if(flags < 0)
    return false;
  return fcntl(s, F_SETFL, b ? (flags & ~O_NONBLOCK) : (flags | O_NONBLOCK)) == 0;
  }

static bool wouldBlock() {
  return errno == EINPROGRESS || errno == EWOULDBLOCK || errno == EAGAIN;
  }

static int pollOne(SocketHandle s, short events, int timeoutMs) {
  pollfd fd = {};
  fd.fd     = s;
  fd.events = events;
  int r     = 0;
  do {
    r = ::poll(&fd, 1, timeoutMs);
    } while(r < 0 && errno == EINTR);
  return r;
  }

static void setSendTimeout(SocketHandle s, int ms) {
  timeval tv = {};
  tv.tv_sec  = ms / 1000;
  tv.tv_usec = (ms % 1000) * 1000;
  setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
  }

static int sendBytes(SocketHandle s, const char* data, size_t size) {
#if defined(MSG_NOSIGNAL)
  return int(::send(s, data, size, MSG_NOSIGNAL));
#else
  return int(::send(s, data, size, 0));
#endif
  }

static int recvBytes(SocketHandle s, char* data, size_t size) {
  int r = 0;
  do {
    r = int(::recv(s, data, size, 0));
    } while(r < 0 && errno == EINTR);
  return r;
  }
#endif

static SocketHandle handle(intptr_t s) {
  return SocketHandle(s);
  }

static int64_t nowMs() {
  using namespace std::chrono;
  return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
  }

static std::string lower(std::string_view s) {
  std::string ret(s);
  for(auto& c : ret)
    c = char(std::tolower(static_cast<unsigned char>(c)));
  return ret;
  }

static std::string_view trim(std::string_view s) {
  while(!s.empty() && (s.front() == ' ' || s.front() == '\t'))
    s.remove_prefix(1);
  while(!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r'))
    s.remove_suffix(1);
  return s;
  }

WsClient::WsClient() : rng(std::random_device{}()) {
  }

WsClient::~WsClient() {
  close();
  }

bool WsClient::isOpen() const {
  return sock != -1;
  }

void WsClient::closeSocket() {
  if(sock == -1)
    return;
  closeHandle(handle(sock));
  sock = -1;
  codec.reset();
  }

void WsClient::close() {
  if(sock == -1)
    return;
  sendFrame(WsCodec::Close, std::string_view("\x03\xE8", 2)); // 1000: normal closure
  closeSocket();
  }

bool WsClient::connect(std::string_view host, uint16_t port, int timeoutMs) {
  closeSocket();
  if(!initSockets())
    return false;

  sockaddr_in addr = {};
  addr.sin_family = AF_INET;
  addr.sin_port   = htons(port);
  if(inet_pton(AF_INET, std::string(host).c_str(), &addr.sin_addr) != 1)
    return false;

  const SocketHandle s = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
#if defined(_WIN32)
  if(s == INVALID_SOCKET)
    return false;
#else
  if(s < 0)
    return false;
#endif
  sock = intptr_t(s);

  if(!setBlocking(s, false)) {
    closeSocket();
    return false;
    }
  if(::connect(s, reinterpret_cast<const sockaddr*>(&addr), sizeof(addr)) != 0) {
    if(!wouldBlock() || pollOne(s, POLLOUT, timeoutMs) <= 0) {
      closeSocket();
      return false;
      }
    int       err = 0;
    socklen_t len = sizeof(err);
    if(getsockopt(s, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&err), &len) != 0 || err != 0) {
      closeSocket();
      return false;
      }
    }
  setBlocking(s, true);

  int one = 1;
  setsockopt(s, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&one), sizeof(one));
#if defined(SO_NOSIGPIPE)
  setsockopt(s, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof(one));
#endif
  setSendTimeout(s, 2000);

  if(!handshake(host, port, timeoutMs)) {
    closeSocket();
    return false;
    }
  return true;
  }

bool WsClient::handshake(std::string_view host, uint16_t port, int timeoutMs) {
  uint8_t nonce[16] = {};
  for(auto& b : nonce)
    b = uint8_t(rng());
  const std::string key = WsCodec::base64(nonce, sizeof(nonce));

  std::string req = "GET / HTTP/1.1\r\n";
  req += "Host: " + std::string(host) + ":" + std::to_string(port) + "\r\n";
  req += "Upgrade: websocket\r\n";
  req += "Connection: Upgrade\r\n";
  req += "Sec-WebSocket-Key: " + key + "\r\n";
  req += "Sec-WebSocket-Version: 13\r\n\r\n";
  if(!sendAll(req))
    return false;

  const int64_t deadline = nowMs() + timeoutMs;
  std::string   resp;
  size_t        end = std::string::npos;
  while(end == std::string::npos) {
    const int64_t left = deadline - nowMs();
    if(left <= 0 || resp.size() > 16 * 1024)
      return false;
    if(pollOne(handle(sock), POLLIN, int(left)) <= 0)
      return false;
    char      chunk[2048];
    const int n = recvBytes(handle(sock), chunk, sizeof(chunk));
    if(n <= 0)
      return false;
    resp.append(chunk, size_t(n));
    end = resp.find("\r\n\r\n");
    }

  const std::string_view head(resp.data(), end + 2);
  if(head.substr(0, 12) != "HTTP/1.1 101")
    return false;

  const std::string lhead = lower(head);
  const size_t      at    = lhead.find("\r\nsec-websocket-accept:");
  if(at == std::string::npos)
    return false;
  const size_t valBegin = at + 23;
  const size_t valEnd   = head.find("\r\n", valBegin);
  if(trim(head.substr(valBegin, valEnd - valBegin)) != WsCodec::acceptKey(key))
    return false;

  codec.reset();
  if(resp.size() > end + 4)
    codec.push(resp.data() + end + 4, resp.size() - end - 4);
  return true;
  }

bool WsClient::sendAll(std::string_view data) {
  while(!data.empty()) {
    const int n = sendBytes(handle(sock), data.data(), data.size());
    if(n <= 0)
      return false;
    data.remove_prefix(size_t(n));
    }
  return true;
  }

bool WsClient::sendFrame(WsCodec::Opcode op, std::string_view payload) {
  if(sock == -1)
    return false;
  uint8_t mask[4] = {};
  for(auto& b : mask)
    b = uint8_t(rng());
  if(sendAll(WsCodec::encode(op, payload, mask)))
    return true;
  closeSocket();
  return false;
  }

bool WsClient::sendText(std::string_view text) {
  return sendFrame(WsCodec::Text, text);
  }

bool WsClient::poll(int timeoutMs, std::vector<std::string>& out) {
  if(sock == -1)
    return false;

  WsCodec::Message msg;
  bool             waited = false;
  while(true) {
    const auto r = codec.next(msg);
    if(r == WsCodec::Result::Error) {
      closeSocket();
      return false;
      }
    if(r == WsCodec::Result::Message) {
      if(msg.op == WsCodec::Text) {
        out.push_back(std::move(msg.payload));
        }
      else if(msg.op == WsCodec::Ping) {
        if(!sendFrame(WsCodec::Pong, msg.payload))
          return false;
        }
      else if(msg.op == WsCodec::Close) {
        sendFrame(WsCodec::Close, msg.payload.substr(0, 2));
        closeSocket();
        return false;
        }
      continue;
      }

    const int ready = pollOne(handle(sock), POLLIN, waited ? 0 : timeoutMs);
    if(ready < 0) {
      closeSocket();
      return false;
      }
    if(ready == 0)
      return true;
    waited = true;

    char      chunk[16 * 1024];
    const int n = recvBytes(handle(sock), chunk, sizeof(chunk));
    if(n <= 0) {
      closeSocket();
      return false;
      }
    codec.push(chunk, size_t(n));
    }
  }
