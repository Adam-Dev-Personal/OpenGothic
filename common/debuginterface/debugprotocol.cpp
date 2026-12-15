#include "debugprotocol.h"

#include <rapidjson/stringbuffer.h>
#include <rapidjson/writer.h>

#include <cstdint>

#include "jsondom.h"

using Writer = rapidjson::Writer<rapidjson::StringBuffer>;

static void str(Writer& w, std::string_view s) {
  w.String(s.data(), rapidjson::SizeType(s.size()));
  }

static void raw(Writer& w, std::string_view json) {
  if(json.empty())
    json = "null";
  w.RawValue(json.data(), json.size(), rapidjson::kObjectType);
  }

static void key(Writer& w, std::string_view k) {
  w.Key(k.data(), rapidjson::SizeType(k.size()));
  }

static void strings(Writer& w, const std::vector<std::string>& list) {
  w.StartArray();
  for(auto& i : list)
    str(w, i);
  w.EndArray();
  }

static void snapshot(Writer& w, const DebugProtocol::Snapshot& s, const std::vector<std::string>& disabledActions) {
  key(w, "state");
  str(w, s.state);
  key(w, "params");
  raw(w, s.params);
  key(w, "data");
  raw(w, s.data);
  key(w, "disabledActions");
  strings(w, disabledActions);
  }

std::string DebugProtocol::hello(const Product& p, const std::vector<std::string>& capabilities,
                                 std::string_view manifest, const Snapshot& s,
                                 const std::vector<std::string>& disabledActions) {
  rapidjson::StringBuffer sb;
  Writer                  w(sb);
  w.StartObject();
  key(w, "t");
  str(w, "hello");
  key(w, "role");
  str(w, "product");
  key(w, "product");
  w.StartObject();
  key(w, "id");
  str(w, p.id);
  key(w, "name");
  str(w, p.name);
  key(w, "version");
  str(w, p.version);
  if(!p.build.empty()) {
    key(w, "build");
    str(w, p.build);
    }
  key(w, "platform");
  str(w, p.platform);
  key(w, "engine");
  str(w, p.engine);
  w.EndObject();
  key(w, "interface");
  str(w, Interface);
  key(w, "capabilities");
  strings(w, capabilities);
  key(w, "manifest");
  raw(w, manifest);
  snapshot(w, s, disabledActions);
  w.EndObject();
  return sb.GetString();
  }

std::string DebugProtocol::state(const Snapshot& s, const std::vector<std::string>& disabledActions) {
  rapidjson::StringBuffer sb;
  Writer                  w(sb);
  w.StartObject();
  key(w, "t");
  str(w, "state");
  snapshot(w, s, disabledActions);
  w.EndObject();
  return sb.GetString();
  }

std::string DebugProtocol::result(const Command& c, const Reply& r, const Snapshot& s,
                                  const std::vector<std::string>& disabledActions) {
  rapidjson::StringBuffer sb;
  Writer                  w(sb);
  w.StartObject();
  key(w, "t");
  str(w, "result");
  key(w, "id");
  raw(w, c.id);
  key(w, "ok");
  w.Bool(r.ok);
  if(r.ok) {
    key(w, "result");
    raw(w, r.result);
    }
  else {
    key(w, "error");
    str(w, r.error);
    }
  snapshot(w, s, disabledActions);
  w.EndObject();
  return sb.GetString();
  }

bool DebugProtocol::parseCommand(std::string_view text, Command& out) {
  rapidjson::Document doc;
  doc.Parse(text.data(), text.size());
  if(doc.HasParseError() || !doc.IsObject())
    return false;
  auto t = doc.FindMember("t");
  if(t == doc.MemberEnd() || !t->value.IsString() || std::string_view(t->value.GetString()) != "command")
    return false;

  out = Command();
  if(auto id = doc.FindMember("id"); id != doc.MemberEnd()) {
    rapidjson::StringBuffer sb;
    Writer                  w(sb);
    id->value.Accept(w);
    out.id = sb.GetString();
    }
  if(auto kind = doc.FindMember("kind"); kind != doc.MemberEnd() && kind->value.IsString())
    out.kind = kind->value.GetString();
  return true;
  }

DebugProtocol::Reply DebugProtocol::execute(const Command& c) {
  Reply r;
  if(c.kind == "ping") {
    r.ok     = true;
    r.result = R"({"pong":true})";
    }
  else if(c.kind == "navigate" || c.kind == "action" || c.kind == "setData" || c.kind == "screenshot") {
    r.error = c.kind + ": not implemented yet (T4b)";
    }
  else {
    r.error = "Unknown command kind \"" + c.kind + "\"";
    }
  return r;
  }

auto DebugProtocol::actionIds(std::string_view manifest) -> std::vector<std::string> {
  std::vector<std::string> ret;
  rapidjson::Document      doc;
  doc.Parse(manifest.data(), manifest.size());
  if(doc.HasParseError() || !doc.IsObject())
    return ret;
  auto actions = doc.FindMember("actions");
  if(actions == doc.MemberEnd() || !actions->value.IsArray())
    return ret;
  for(auto& a : actions->value.GetArray()) {
    if(!a.IsObject())
      continue;
    auto id = a.FindMember("id");
    if(id != a.MemberEnd() && id->value.IsString())
      ret.emplace_back(id->value.GetString());
    }
  return ret;
  }

std::string DebugProtocol::validUtf8(std::string_view s) {
  std::string ret;
  ret.reserve(s.size());
  for(size_t i = 0; i < s.size();) {
    const auto c   = uint8_t(s[i]);
    size_t     len = 0;
    if(c < 0x80)
      len = 1;
    else if(c >= 0xC2 && c <= 0xDF)
      len = 2;
    else if(c >= 0xE0 && c <= 0xEF)
      len = 3;
    else if(c >= 0xF0 && c <= 0xF4)
      len = 4;

    bool ok = len > 0 && i + len <= s.size();
    for(size_t r = 1; ok && r < len; ++r)
      ok = (uint8_t(s[i + r]) & 0xC0) == 0x80;
    if(ok && len == 3) {
      const auto c1 = uint8_t(s[i + 1]);
      ok            = !(c == 0xE0 && c1 < 0xA0) && !(c == 0xED && c1 >= 0xA0);
      }
    if(ok && len == 4) {
      const auto c1 = uint8_t(s[i + 1]);
      ok            = !(c == 0xF0 && c1 < 0x90) && !(c == 0xF4 && c1 >= 0x90);
      }

    if(ok) {
      ret.append(s.substr(i, len));
      i += len;
      }
    else {
      ret.push_back('?');
      i += 1;
      }
    }
  return ret;
  }
