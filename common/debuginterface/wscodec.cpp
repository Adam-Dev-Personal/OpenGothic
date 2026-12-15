#include "wscodec.h"

static uint32_t rotl(uint32_t v, uint32_t n) {
  return (v << n) | (v >> (32u - n));
  }

static void sha1Block(uint32_t h[5], const uint8_t* blk) {
  uint32_t w[80] = {};
  for(size_t i = 0; i < 16; ++i)
    w[i] = uint32_t(blk[i * 4]) << 24 | uint32_t(blk[i * 4 + 1]) << 16 | uint32_t(blk[i * 4 + 2]) << 8 |
           uint32_t(blk[i * 4 + 3]);
  for(size_t i = 16; i < 80; ++i)
    w[i] = rotl(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);

  uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4];
  for(size_t i = 0; i < 80; ++i) {
    uint32_t f = 0, k = 0;
    if(i < 20) {
      f = (b & c) | (~b & d);
      k = 0x5A827999;
      }
    else if(i < 40) {
      f = b ^ c ^ d;
      k = 0x6ED9EBA1;
      }
    else if(i < 60) {
      f = (b & c) | (b & d) | (c & d);
      k = 0x8F1BBCDC;
      }
    else {
      f = b ^ c ^ d;
      k = 0xCA62C1D6;
      }
    const uint32_t t = rotl(a, 5) + f + e + k + w[i];

    e = d;
    d = c;
    c = rotl(b, 30);
    b = a;
    a = t;
    }
  h[0] += a;
  h[1] += b;
  h[2] += c;
  h[3] += d;
  h[4] += e;
  }

auto WsCodec::sha1(std::string_view data) -> std::array<uint8_t, 20> {
  uint32_t h[5] = {0x67452301, 0xEFCDAB89, 0x98BADCFE, 0x10325476, 0xC3D2E1F0};

  const auto* src  = reinterpret_cast<const uint8_t*>(data.data());
  size_t      full = data.size() / 64;
  for(size_t i = 0; i < full; ++i)
    sha1Block(h, src + i * 64);

  uint8_t      tail[128] = {};
  const size_t rest = data.size() % 64;
  for(size_t i = 0; i < rest; ++i)
    tail[i] = src[full * 64 + i];
  tail[rest] = 0x80;

  const size_t   tailSize = rest < 56 ? 64 : 128;
  const uint64_t bits     = uint64_t(data.size()) * 8u;
  for(size_t i = 0; i < 8; ++i)
    tail[tailSize - 1 - i] = uint8_t(bits >> (8 * i));
  for(size_t i = 0; i < tailSize; i += 64)
    sha1Block(h, tail + i);

  std::array<uint8_t, 20> ret = {};
  for(size_t i = 0; i < 20; ++i)
    ret[i] = uint8_t(h[i / 4] >> (24 - 8 * (i % 4)));
  return ret;
  }

std::string WsCodec::base64(const uint8_t* data, size_t size) {
  static const char abc[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  std::string       ret;
  ret.reserve((size + 2) / 3 * 4);
  for(size_t i = 0; i < size; i += 3) {
    const uint32_t b0 = data[i];
    const uint32_t b1 = i + 1 < size ? data[i + 1] : 0;
    const uint32_t b2 = i + 2 < size ? data[i + 2] : 0;
    const uint32_t v  = (b0 << 16) | (b1 << 8) | b2;
    ret.push_back(abc[(v >> 18) & 63]);
    ret.push_back(abc[(v >> 12) & 63]);
    ret.push_back(i + 1 < size ? abc[(v >> 6) & 63] : '=');
    ret.push_back(i + 2 < size ? abc[v & 63] : '=');
    }
  return ret;
  }

std::string WsCodec::acceptKey(std::string_view secKey) {
  std::string s(secKey);
  s += "258EAFA5-E914-47DA-95CA-C5AB0DC85B11";
  const auto hash = sha1(s);
  return base64(hash.data(), hash.size());
  }

std::string WsCodec::encode(Opcode op, std::string_view payload, const uint8_t* mask, bool fin) {
  std::string  ret;
  const size_t len = payload.size();
  ret.reserve(len + 14);
  ret.push_back(char((fin ? 0x80 : 0x00) | op));

  const uint8_t maskBit = mask != nullptr ? 0x80 : 0x00;
  if(len < 126) {
    ret.push_back(char(maskBit | uint8_t(len)));
    }
  else if(len <= 0xFFFF) {
    ret.push_back(char(maskBit | 126));
    ret.push_back(char(uint8_t(len >> 8)));
    ret.push_back(char(uint8_t(len)));
    }
  else {
    ret.push_back(char(maskBit | 127));
    for(int i = 7; i >= 0; --i)
      ret.push_back(char(uint8_t(uint64_t(len) >> (8 * i))));
    }

  if(mask == nullptr) {
    ret.append(payload);
    return ret;
    }
  ret.append(reinterpret_cast<const char*>(mask), 4);
  for(size_t i = 0; i < len; ++i)
    ret.push_back(char(uint8_t(payload[i]) ^ mask[i % 4]));
  return ret;
  }

void WsCodec::push(const char* data, size_t size) {
  buf.append(data, size);
  }

void WsCodec::reset() {
  buf.clear();
  fragments.clear();
  err.clear();
  at         = 0;
  inFragment = false;
  }

WsCodec::Result WsCodec::fail(std::string_view why) {
  err = why;
  return Result::Error;
  }

WsCodec::Result WsCodec::next(Message& out) {
  if(!err.empty())
    return Result::Error;

  while(true) {
    const size_t avail = buf.size() - at;
    if(avail < 2)
      return Result::NeedMore;

    const auto* p = reinterpret_cast<const uint8_t*>(buf.data() + at);
    if((p[0] & 0x70) != 0)
      return fail("reserved bits set");

    const bool fin    = (p[0] & 0x80) != 0;
    const auto op     = Opcode(p[0] & 0x0F);
    const bool masked = (p[1] & 0x80) != 0;
    uint64_t   len    = p[1] & 0x7F;
    size_t     hdr    = 2;
    if(len == 126) {
      if(avail < 4)
        return Result::NeedMore;
      len = uint64_t(p[2]) << 8 | p[3];
      hdr = 4;
      }
    else if(len == 127) {
      if(avail < 10)
        return Result::NeedMore;
      len = 0;
      for(size_t i = 0; i < 8; ++i)
        len = (len << 8) | p[2 + i];
      hdr = 10;
      }
    if(len > MaxMessageSize)
      return fail("frame too large");

    const size_t maskAt = hdr;
    if(masked)
      hdr += 4;
    if(avail < hdr + len)
      return Result::NeedMore;

    std::string payload(buf.data() + at + hdr, size_t(len));
    if(masked) {
      for(size_t i = 0; i < payload.size(); ++i)
        payload[i] = char(uint8_t(payload[i]) ^ p[maskAt + i % 4]);
      }
    at += hdr + size_t(len);
    if(at == buf.size()) {
      buf.clear();
      at = 0;
      }
    else if(at > 64u * 1024u) {
      buf.erase(0, at);
      at = 0;
      }

    if((op & 0x8) != 0) {
      if(op != Close && op != Ping && op != Pong)
        return fail("unknown control opcode");
      if(!fin || len > 125)
        return fail("invalid control frame");
      out.op      = op;
      out.payload = std::move(payload);
      return Result::Message;
      }

    if(op == Continuation) {
      if(!inFragment)
        return fail("unexpected continuation frame");
      if(fragments.size() + payload.size() > MaxMessageSize)
        return fail("message too large");
      fragments += payload;
      if(!fin)
        continue;
      out.op      = fragmentOp;
      out.payload = std::move(fragments);
      fragments.clear();
      inFragment = false;
      return Result::Message;
      }

    if(op != Text && op != Binary)
      return fail("unknown data opcode");
    if(inFragment)
      return fail("new message inside a fragmented message");
    if(fin) {
      out.op      = op;
      out.payload = std::move(payload);
      return Result::Message;
      }
    inFragment = true;
    fragmentOp = op;
    fragments  = std::move(payload);
    }
  }
