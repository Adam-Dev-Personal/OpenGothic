#include "debugprotocol.h"

#include <rapidjson/stringbuffer.h>
#include <rapidjson/writer.h>

#include <algorithm>
#include <cmath>
#include <cstdint>

#include "game/mapopeneditems.h"
#include "game/mappins.h"
#include "game/mapzones.h"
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
  if(!p.instance.empty()) {
    key(w, "instance");
    str(w, p.instance);
    }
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

std::string DebugProtocol::manifest(std::string_view manifest) {
  rapidjson::StringBuffer sb;
  Writer                  w(sb);
  w.StartObject();
  key(w, "t");
  str(w, "manifest");
  key(w, "manifest");
  raw(w, manifest);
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
  for(auto k : {"stateId", "actionId"}) {
    if(auto v = doc.FindMember(k); v != doc.MemberEnd() && v->value.IsString())
      out.target = v->value.GetString();
    }
  for(auto k : {"params", "patch"}) {
    if(auto v = doc.FindMember(k); v != doc.MemberEnd()) {
      rapidjson::StringBuffer sb;
      Writer                  w(sb);
      v->value.Accept(w);
      out.params = sb.GetString();
      }
    }
  if(auto v = doc.FindMember("maxWidth"); v != doc.MemberEnd() && v->value.IsNumber() && v->value.GetDouble() >= 1)
    out.maxWidth = uint32_t(std::clamp(v->value.GetDouble(), 16.0, 4096.0));
  if(auto v = doc.FindMember("format"); v != doc.MemberEnd() && v->value.IsString())
    out.format = v->value.GetString();
  return true;
  }

bool DebugProtocol::parseWelcome(std::string_view text, std::string& hubVersion) {
  rapidjson::Document doc;
  doc.Parse(text.data(), text.size());
  if(doc.HasParseError() || !doc.IsObject())
    return false;
  auto t = doc.FindMember("t");
  if(t == doc.MemberEnd() || !t->value.IsString() || std::string_view(t->value.GetString()) != "welcome")
    return false;
  hubVersion.clear();
  if(auto hub = doc.FindMember("hub"); hub != doc.MemberEnd() && hub->value.IsObject())
    if(auto v = hub->value.FindMember("version"); v != hub->value.MemberEnd() && v->value.IsString())
      hubVersion = v->value.GetString();
  return true;
  }

DebugProtocol::Reply DebugProtocol::execute(const Command& c) {
  Reply r;
  if(c.kind == "ping") {
    r.ok     = true;
    r.result = R"({"pong":true})";
    }
  else {
    r.error = "Unknown command kind \"" + c.kind + "\"";
    }
  return r;
  }

// Parses a params object; null and absent count as an empty object.
static bool parseObject(std::string_view json, rapidjson::Document& doc, std::string_view what, std::string& error) {
  doc.Parse(json.data(), json.size());
  if(!doc.HasParseError() && doc.IsNull())
    doc.SetObject();
  if(doc.HasParseError() || !doc.IsObject()) {
    error = std::string(what) + ": params must be an object";
    return false;
    }
  return true;
  }

static const rapidjson::Value* member(const rapidjson::Value& obj, std::initializer_list<const char*> keys) {
  for(auto k : keys) {
    auto it = obj.FindMember(k);
    if(it != obj.MemberEnd() && !it->value.IsNull())
      return &it->value;
    }
  return nullptr;
  }

static bool unknownKeys(const rapidjson::Value& obj, std::initializer_list<const char*> known, std::string_view what,
                        std::string& error) {
  for(auto& m : obj.GetObject()) {
    const std::string_view k(m.name.GetString(), m.name.GetStringLength());
    if(std::none_of(known.begin(), known.end(), [&](const char* i) { return k == i; })) {
      error = std::string(what) + ": unknown parameter \"" + std::string(k) + "\"";
      return true;
      }
    }
  return false;
  }

static bool stringArg(const rapidjson::Value& obj, std::initializer_list<const char*> keys, std::string& out,
                      std::string_view what, std::string& error) {
  auto v = member(obj, keys);
  if(v == nullptr || !v->IsString() || v->GetStringLength() == 0) {
    error = std::string(what) + ": parameter \"" + *keys.begin() + "\" (non-empty string) is required";
    return false;
    }
  out.assign(v->GetString(), v->GetStringLength());
  return true;
  }

// Absent keeps `out` (the default) unless required.
static bool intArg(const rapidjson::Value& obj, std::initializer_list<const char*> keys, int& out, int min, int max,
                   bool required, std::string_view what, std::string& error) {
  auto v = member(obj, keys);
  if(v == nullptr && !required)
    return true;
  if(v == nullptr || !v->IsInt() || v->GetInt() < min || v->GetInt() > max) {
    error = std::string(what) + ": parameter \"" + *keys.begin() + "\" must be an integer from " + std::to_string(min) +
            " to " + std::to_string(max);
    return false;
    }
  out = v->GetInt();
  return true;
  }

// Absent keeps `out` (the default) unless required.
static bool numberArg(const rapidjson::Value& obj, const char* key, float& out, double min, double max, bool required,
                      std::string_view what, std::string& error) {
  auto v = member(obj, {key});
  if(v == nullptr && !required)
    return true;
  if(v == nullptr || !v->IsNumber() || !std::isfinite(v->GetDouble()) || v->GetDouble() < min ||
     v->GetDouble() > max) {
    error = std::string(what) + ": parameter \"" + key + "\" must be a number from " + std::to_string(int64_t(min)) +
            " to " + std::to_string(int64_t(max));
    return false;
    }
  out = float(v->GetDouble());
  return true;
  }

static std::string jsonText(const rapidjson::Value& v) {
  rapidjson::StringBuffer sb;
  Writer                  w(sb);
  v.Accept(w);
  return sb.GetString();
  }

int DebugProtocol::parseSlot(std::string_view json) {
  rapidjson::Document doc;
  doc.Parse(json.data(), json.size());
  if(doc.HasParseError())
    return -1;
  if(doc.IsInt())
    return doc.GetInt() >= 0 && doc.GetInt() <= 20 ? doc.GetInt() : -1;
  if(!doc.IsString())
    return -1;
  const std::string_view s(doc.GetString(), doc.GetStringLength());
  if(s == "q" || s == "Q" || s == "quick")
    return 0;
  if(s.empty() || s.size() > 2 || !std::all_of(s.begin(), s.end(), [](char c) { return c >= '0' && c <= '9'; }))
    return -1;
  const int slot = std::stoi(std::string(s));
  return slot <= 20 ? slot : -1;
  }

bool DebugProtocol::isMapBounds(int32_t w, int32_t h) {
  return w != 0 && h != 0;
  }

std::string DebugProtocol::saveFile(int slot) {
  return "save_slot_" + std::to_string(slot) + ".sav";
  }

bool DebugProtocol::parseNavigate(const Command& c, Navigate& out, std::string& error) {
  out       = Navigate();
  out.state = c.target;
  if(c.target != "main_menu" && c.target != "in_world") {
    error = "navigate: \"" + c.target +
            "\" cannot be reached by navigate; jumpable states are main_menu and in_world, other screens are reached "
            "with actions";
    return false;
    }
  rapidjson::Document doc;
  if(!parseObject(c.params, doc, "navigate", error))
    return false;

  if(c.target == "main_menu") {
    if(unknownKeys(doc, {"menu", "inGame"}, "navigate main_menu", error))
      return false;
    if(auto m = member(doc, {"menu"})) {
      const std::string_view menu = m->IsString() ? m->GetString() : "";
      if(menu != "main" && menu != "status" && menu != "log") {
        error = "navigate main_menu: \"menu\" must be main, status or log";
        return false;
        }
      out.menu = menu;
      }
    return true;
    }

  if(unknownKeys(doc, {"save", "newGame"}, "navigate in_world", error))
    return false;
  if(auto n = member(doc, {"newGame"})) {
    if(!n->IsBool()) {
      error = "navigate in_world: \"newGame\" must be a boolean";
      return false;
      }
    out.newGame = n->GetBool();
    }
  if(auto sv = member(doc, {"save"})) {
    out.slot = parseSlot(jsonText(*sv));
    if(out.slot < 0) {
      error = "navigate in_world: \"save\" must be a slot 1-20 or \"q\" for the quick save";
      return false;
      }
    }
  if(out.newGame && out.slot >= 0) {
    error = "navigate in_world: pass either \"save\" or \"newGame\", not both";
    return false;
    }
  return true;
  }

bool DebugProtocol::parseAction(const Command& c, Action& out, std::string& error) {
  out    = Action();
  out.id = c.target;

  const std::string   what = "action " + c.target;
  rapidjson::Document doc;
  if(!parseObject(c.params, doc, what, error))
    return false;

  const auto& id = out.id;
  if(id == "marvin")
    return stringArg(doc, {"command"}, out.text, what, error);
  if(id == "teleport_waypoint")
    return stringArg(doc, {"waypoint"}, out.text, what, error);
  if(id == "give_item") {
    return stringArg(doc, {"item", "instance"}, out.text, what, error) &&
           intArg(doc, {"count", "amount"}, out.count, 1, 10000, false, what, error);
    }
  if(id == "set_time") {
    return intArg(doc, {"hour"}, out.hour, 0, 23, true, what, error) &&
           intArg(doc, {"minute"}, out.minute, 0, 59, false, what, error) &&
           intArg(doc, {"day"}, out.day, 0, 100000, false, what, error);
    }
  if(id == "load_save") {
    auto sv  = member(doc, {"slot"});
    out.slot = sv == nullptr ? -1 : parseSlot(jsonText(*sv));
    if(out.slot < 0) {
      error = what + ": parameter \"slot\" must be 1-20 or \"q\" for the quick save";
      return false;
      }
    return true;
    }
  if(id == "open_document")
    return stringArg(doc, {"item"}, out.text, what, error);
  if(id == "dialog_choose")
    return intArg(doc, {"index"}, out.index, 0, 255, true, what, error);
  if(id == "add_map_pin") {
    if(unknownKeys(doc, {"x", "z", "type", "label"}, what, error))
      return false;
    if(!numberArg(doc, "x", out.x, -1e7, 1e7, true, what, error) ||
       !numberArg(doc, "z", out.z, -1e7, 1e7, true, what, error))
      return false;
    std::string   type;
    MapPins::Type t = MapPins::Type::Note;
    if(!stringArg(doc, {"type"}, type, what, error))
      return false;
    if(!MapPins::typeFromId(type, t)) {
      error = what + ": parameter \"type\" must be merchant, teacher, loot, quest, danger or note";
      return false;
      }
    out.type = int(t);
    if(auto l = member(doc, {"label"})) {
      if(!l->IsString()) {
        error = what + ": parameter \"label\" must be a string";
        return false;
        }
      out.label = MapPins::clampLabel(validUtf8(std::string_view(l->GetString(), l->GetStringLength())));
      }
    return true;
    }
  if(id == "remove_map_pin") {
    if(unknownKeys(doc, {"index", "all"}, what, error))
      return false;
    if(auto v = member(doc, {"all"})) {
      if(!v->IsBool() || !v->GetBool() || member(doc, {"index"}) != nullptr) {
        error = what + ": parameter \"all\" must be true and comes without \"index\"";
        return false;
        }
      out.all = true;
      return true;
      }
    return intArg(doc, {"index"}, out.index, 0, int(MapPins::MaxPerWorld) - 1, true, what, error);
    }
  if(id == "map_click") {
    if(unknownKeys(doc, {"u", "v", "button", "cell"}, what, error))
      return false;
    // a cell id of the last result replaces the position
    const bool hasCell = member(doc, {"cell"}) != nullptr;
    if(hasCell) {
      if(!stringArg(doc, {"cell"}, out.text, what, error))
        return false;
      if(member(doc, {"u"}) != nullptr || member(doc, {"v"}) != nullptr) {
        error = what + ": parameter \"cell\" comes without \"u\" and \"v\"";
        return false;
        }
      }
    else if(!numberArg(doc, "u", out.u, -1, 2, true, what, error) || !numberArg(doc, "v", out.v, -1, 2, true, what, error)) {
      return false;
      }
    if(auto b = member(doc, {"button"})) {
      const std::string_view name = b->IsString() ? std::string_view(b->GetString(), b->GetStringLength()) : "";
      if(name == "none")
        out.button = 0;
      else if(name == "left")
        out.button = 1;
      else if(name == "right")
        out.button = 2;
      else {
        error = what + ": parameter \"button\" must be left, right or none";
        return false;
        }
      }
    if(hasCell && out.button != 1) {
      error = what + ": a \"cell\" is picked with the left button";
      return false;
      }
    return true;
    }
  if(id == "map_waypoint") {
    // {"op":"set"[,"x":..,"z":..]} (no position = the hero's) or {"op":"clear"}
    if(unknownKeys(doc, {"op", "x", "z"}, what, error) || !stringArg(doc, {"op"}, out.text, what, error))
      return false;
    if(out.text != "set" && out.text != "clear") {
      error = what + ": parameter \"op\" must be set or clear";
      return false;
      }
    const bool hasX = member(doc, {"x"}) != nullptr, hasZ = member(doc, {"z"}) != nullptr;
    if(out.text == "clear" && (hasX || hasZ)) {
      error = what + ": \"clear\" takes no position";
      return false;
      }
    if(hasX != hasZ) {
      error = what + ": parameters \"x\" and \"z\" come together (or neither, for the hero's position)";
      return false;
      }
    out.hasPos = hasX;
    return numberArg(doc, "x", out.x, -1e7, 1e7, false, what, error) &&
           numberArg(doc, "z", out.z, -1e7, 1e7, false, what, error);
    }
  if(id == "map_focus") {
    // {"zone":"city_market"} or {"x":..,"z":..,"w":..,"h":..} (world rectangle), plus "highlight" (default true)
    if(unknownKeys(doc, {"zone", "x", "z", "w", "h", "highlight"}, what, error))
      return false;
    if(auto v = member(doc, {"highlight"})) {
      if(!v->IsBool()) {
        error = what + ": parameter \"highlight\" must be a boolean";
        return false;
        }
      out.highlight = v->GetBool();
      }
    const bool hasZone = member(doc, {"zone"}) != nullptr;
    const bool hasRect = member(doc, {"x"}) != nullptr || member(doc, {"z"}) != nullptr ||
                         member(doc, {"w"}) != nullptr || member(doc, {"h"}) != nullptr;
    if(hasZone == hasRect) {
      error = what + ": give either \"zone\" or the rectangle \"x\", \"z\", \"w\", \"h\"";
      return false;
      }
    if(hasZone) {
      if(!stringArg(doc, {"zone"}, out.text, what, error))
        return false;
      if(!MapZones::isValidId(out.text)) {
        error = what + ": parameter \"zone\" is not a valid zone id";
        return false;
        }
      return true;
      }
    return numberArg(doc, "x", out.x, -1e7, 1e7, true, what, error) &&
           numberArg(doc, "z", out.z, -1e7, 1e7, true, what, error) &&
           numberArg(doc, "w", out.w, -1e7, 1e7, true, what, error) &&
           numberArg(doc, "h", out.h, -1e7, 1e7, true, what, error);
    }
  if(id == "map_back") {
    // Esc (back: popups, sub-map, zoom, then closes the map) or Home (whole map, never closes)
    out.text = "back";
    if(unknownKeys(doc, {"op"}, what, error))
      return false;
    if(member(doc, {"op"}) != nullptr && !stringArg(doc, {"op"}, out.text, what, error))
      return false;
    if(out.text != "back" && out.text != "home") {
      error = what + ": parameter \"op\" must be back or home";
      return false;
      }
    return true;
    }
  if(id == "map_opened_item") {
    // {"op":"add","item":"ItWr_Map_NewWorld_City"} or {"op":"clear"}
    if(unknownKeys(doc, {"op", "item"}, what, error) || !stringArg(doc, {"op"}, out.text, what, error))
      return false;
    if(out.text != "add" && out.text != "clear") {
      error = what + ": parameter \"op\" must be add or clear";
      return false;
      }
    const bool hasItem = member(doc, {"item"}) != nullptr;
    if(out.text == "clear" && hasItem) {
      error = what + ": \"clear\" takes no item";
      return false;
      }
    if(out.text == "add") {
      if(!stringArg(doc, {"item"}, out.label, what, error))
        return false;
      if(!MapOpenedItems::isValidName(out.label)) {
        error = what + ": parameter \"item\" is not a valid item instance name";
        return false;
        }
      }
    return true;
    }
  if(id == "map_zoom") {
    out.u = 0.5f;
    out.v = 0.5f;
    return !unknownKeys(doc, {"level", "centerU", "centerV"}, what, error) &&
           numberArg(doc, "level", out.level, 1, 4, true, what, error) &&
           numberArg(doc, "centerU", out.u, 0, 1, false, what, error) &&
           numberArg(doc, "centerV", out.v, 0, 1, false, what, error);
    }
  if(id == "new_game") {
    if(unknownKeys(doc, {"intro"}, what, error))
      return false;
    if(auto v = member(doc, {"intro"})) {
      if(!v->IsBool()) {
        error = what + ": parameter \"intro\" must be a boolean";
        return false;
        }
      out.intro = v->GetBool();
      }
    return true;
    }
  if(id == "trigger_hint") {
    if(unknownKeys(doc, {"id", "kind"}, what, error) || !stringArg(doc, {"id"}, out.text, what, error))
      return false;
    for(auto& ch : out.text)
      if(ch >= 'a' && ch <= 'z')
        ch = char(ch - 'a' + 'A');
    out.log = out.text.rfind("LOG_", 0) == 0;
    if(auto k = member(doc, {"kind"})) {
      const std::string_view kind = k->IsString() ? std::string_view(k->GetString(), k->GetStringLength()) : "";
      if(kind != "dialog" && kind != "log") {
        error = what + ": parameter \"kind\" must be dialog or log";
        return false;
        }
      out.log = kind == "log";
      }
    return true;
    }
  if(id == "track_quest") {
    // empty = stop tracking
    auto quest = member(doc, {"quest"});
    auto note  = member(doc, {"note"});
    if(unknownKeys(doc, {"quest", "note"}, what, error))
      return false;
    auto v = quest != nullptr ? quest : note;
    if(v == nullptr || !v->IsString() || (quest != nullptr && note != nullptr)) {
      error = what + ": either parameter \"quest\" or \"note\" (string, empty = none) is required";
      return false;
      }
    out.note = v == note;
    out.text.assign(v->GetString(), v->GetStringLength());
    return true;
    }
  for(auto i : {"heal", "quick_save", "open_inventory", "close_inventory", "open_map", "dialog_skip"})
    if(id == i)
      return true;
  error = "Unknown action \"" + id + "\"";
  return false;
  }

bool DebugProtocol::parseDataPatch(std::string_view patch, DataPatch& out, std::string& error) {
  static const char* writable = "writable: time.hour, time.minute, player.hp, player.mana, player.gold";
  out = DataPatch();

  rapidjson::Document doc;
  doc.Parse(patch.data(), patch.size());
  if(doc.HasParseError() || !doc.IsObject()) {
    error = "setData: patch must be an object";
    return false;
    }

  struct Field {
    const char* group;
    const char* name;
    int*        dst;
    int         max;
    };
  const Field fields[] = {
    {"time",   "hour",   &out.hour,   23     },
    {"time",   "minute", &out.minute, 59     },
    {"player", "hp",     &out.hp,     1000000},
    {"player", "mana",   &out.mana,   1000000},
    {"player", "gold",   &out.gold,   1000000},
  };

  bool any = false;
  for(auto& g : doc.GetObject()) {
    const std::string group = g.name.GetString();
    if(group != "time" && group != "player") {
      error = "setData: \"" + group + "\" is read-only; " + writable;
      return false;
      }
    if(!g.value.IsObject()) {
      error = "setData: \"" + group + "\" must be an object; " + writable;
      return false;
      }
    for(auto& f : g.value.GetObject()) {
      const std::string name = f.name.GetString();
      const Field*      dst  = nullptr;
      for(auto& i : fields)
        if(group == i.group && name == i.name)
          dst = &i;
      if(dst == nullptr) {
        error = "setData: \"" + group + "." + name + "\" is read-only; " + writable;
        return false;
        }
      if(!f.value.IsInt() || f.value.GetInt() < 0 || f.value.GetInt() > dst->max) {
        error = "setData: \"" + group + "." + name + "\" must be an integer from 0 to " + std::to_string(dst->max);
        return false;
        }
      *dst->dst = f.value.GetInt();
      any       = true;
      }
    }
  if(!any) {
    error = std::string("setData: patch changes nothing; ") + writable;
    return false;
    }
  return true;
  }

bool DebugProtocol::parseScreenshot(const Command& c, std::string& error) {
  if(c.format != "png" && c.format != "jpeg") {
    error = "screenshot: format must be png or jpeg";
    return false;
    }
  return true;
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

auto DebugProtocol::actionStates(std::string_view manifest)
  -> std::vector<std::pair<std::string, std::vector<std::string>>> {
  std::vector<std::pair<std::string, std::vector<std::string>>> ret;
  rapidjson::Document                                           doc;
  doc.Parse(manifest.data(), manifest.size());
  if(doc.HasParseError() || !doc.IsObject())
    return ret;
  auto actions = doc.FindMember("actions");
  if(actions == doc.MemberEnd() || !actions->value.IsArray())
    return ret;
  for(auto& a : actions->value.GetArray()) {
    auto id = a.IsObject() ? a.FindMember("id") : a.MemberEnd();
    if(!a.IsObject() || id == a.MemberEnd() || !id->value.IsString())
      continue;
    std::vector<std::string> states;
    if(auto in = a.FindMember("availableIn"); in != a.MemberEnd() && in->value.IsArray())
      for(auto& st : in->value.GetArray())
        if(st.IsString())
          states.emplace_back(st.GetString());
    ret.emplace_back(id->value.GetString(), std::move(states));
    }
  return ret;
  }

void DebugProtocol::scaleRgb(const uint8_t* rgba, uint32_t w, uint32_t h, uint32_t maxWidth,
                             std::vector<uint8_t>& out, uint32_t& outW, uint32_t& outH) {
  outW = std::max(1u, std::min(w, maxWidth));
  outH = std::max(1u, uint32_t(std::lround(double(h) * double(outW) / double(std::max(1u, w)))));
  outH = std::min(outH, std::max(1u, h));
  out.assign(size_t(outW) * outH * 3, 0);
  if(w == 0 || h == 0)
    return;

  for(uint32_t oy = 0; oy < outH; ++oy) {
    const uint32_t y0 = uint32_t(uint64_t(oy) * h / outH);
    const uint32_t y1 = std::max(y0 + 1, uint32_t(uint64_t(oy + 1) * h / outH));
    for(uint32_t ox = 0; ox < outW; ++ox) {
      const uint32_t x0 = uint32_t(uint64_t(ox) * w / outW);
      const uint32_t x1 = std::max(x0 + 1, uint32_t(uint64_t(ox + 1) * w / outW));
      uint64_t       sum[3] = {};
      for(uint32_t y = y0; y < y1; ++y) {
        const uint8_t* px = rgba + (size_t(y) * w + x0) * 4;
        for(uint32_t x = x0; x < x1; ++x, px += 4) {
          sum[0] += px[0];
          sum[1] += px[1];
          sum[2] += px[2];
          }
        }
      const uint64_t n   = uint64_t(x1 - x0) * (y1 - y0);
      uint8_t*       dst = out.data() + (size_t(oy) * outW + ox) * 3;
      for(int c = 0; c < 3; ++c)
        dst[c] = uint8_t((sum[c] + n / 2) / n);
      }
    }
  }

std::string DebugProtocol::image(std::string_view mime, std::string_view base64, uint32_t w, uint32_t h) {
  rapidjson::StringBuffer sb;
  Writer                  wr(sb);
  wr.StartObject();
  key(wr, "mime");
  str(wr, mime);
  key(wr, "data");
  str(wr, base64);
  key(wr, "width");
  wr.Uint(w);
  key(wr, "height");
  wr.Uint(h);
  wr.EndObject();
  return sb.GetString();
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
