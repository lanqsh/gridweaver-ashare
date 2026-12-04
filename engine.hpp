#pragma once
#include <algorithm>
#include <cstdint>
#include <iterator>
#include <limits>
#include <map>
#include <nlohmann/json.hpp>
#include <regex>
#include <set>
#include <stdexcept>
#include <string>

namespace ash {
using json = nlohmann::json;

inline int ReadInteger(const json& object, const char* key, int minimum = 1) {
  const auto& value = object.at(key);
  if (!value.is_number_integer() || value < minimum ||
      value > std::numeric_limits<int>::max())
    throw std::invalid_argument(std::string("Integer out of range: ") + key);
  return value.get<int>();
}
inline void RebuildOrders(json& s) {
  const auto& c = s.at("config");
  int step = c.at("step"), lower = c.at("lower"), upper = c.at("upper"),
      size = c.at("quantity"), levels = c.at("levels");
  int price = s.at("last_price").is_null() ? c.at("anchor").get<int>()
                                           : s.at("last_price").get<int>();
  std::map<int, std::int64_t> held;
  std::int64_t confirmed = c.at("initial"), estimated = confirmed;
  for (auto& trade : s.at("trades")) {
    trade["unmatched"] = false;
    if (trade.at("status") != "simulated" && trade.at("status") != "confirmed")
      continue;
    int level = trade.at("level"), qty = trade.at("quantity");
    auto change = trade.at("side") == "buy" ? qty : -qty;
    estimated += change;
    if (trade.at("status") == "confirmed") confirmed += change;
    held[level] += change;
    trade["unmatched"] = held[level] < 0 || held[level] > size;
  }
  s["confirmed"] = confirmed;
  s["estimated"] = estimated;
  std::set<int, std::greater<int>> targets;
  int aligned = price - price % step;
  for (int i = 1; i <= levels; ++i) {
    std::int64_t p = static_cast<std::int64_t>(aligned) -
                     static_cast<std::int64_t>(i) * step;
    if (p < lower) break;
    if (p + step <= upper) targets.insert(static_cast<int>(p));
  }
  for (auto [p, q] : held)
    if (q != 0) targets.insert(p);
  for (const auto& entry : s.at("blocked"))
    targets.insert(entry.at("level").get<int>());
  json orders = json::array();
  for (auto level : targets) {
    auto qty = held[level];
    if (qty < 0 || qty > size) continue;
    auto add = [&](const char* side, int limit, std::int64_t n) {
      if (n > 0)
        orders.push_back({{"side", side},
                          {"level", level},
                          {"price", limit},
                          {"quantity", n}});
    };
    add("buy", level, size - qty);
    add("sell", level + step, qty);
  }
  s["orders"] = std::move(orders);
}

inline json CreateStrategy(json c) {
  auto symbol = c.at("symbol").get<std::string>();
  if (symbol.size() == 6)
    symbol = (symbol.front() == '6' ? "sh" : "sz") + symbol;
  if (!std::regex_match(symbol, std::regex("(sh6[0-9]{5}|sz[03][0-9]{5})")))
    throw std::invalid_argument("Enter a Shanghai or Shenzhen A-share symbol.");
  c["symbol"] = symbol;
  int lower = ReadInteger(c, "lower"), upper = ReadInteger(c, "upper"),
      step = ReadInteger(c, "step"), anchor = ReadInteger(c, "anchor");
  int qty = ReadInteger(c, "quantity"), levels = ReadInteger(c, "levels");
  ReadInteger(c, "initial", 0);
  if (anchor < lower || anchor > upper || upper - lower < step || qty % 100 ||
      levels > 100)
    throw std::invalid_argument(
        "Check the price range, whole-lot quantity, and number of levels "
        "(maximum 100).");
  json s = {{"config", c},
            {"last_price", nullptr},
            {"last_time", ""},
            {"version", 1},
            {"trades", json::array()},
            {"history", json::array()},
            {"blocked", json::array()}};
  RebuildOrders(s);
  return s;
}
inline bool IsTouched(const json& o, int price) {
  return o.at("side") == "buy" ? price <= o.at("price").get<int>()
                               : price >= o.at("price").get<int>();
}
inline void BlockLevel(json& s, const json& trade) {
  int p = trade.at("level");
  std::string side = trade.at("side");
  int limit = side == "buy" ? p : p + s.at("config").at("step").get<int>();
  json item = {{"level", p}, {"price", limit}, {"side", side}};
  auto& blocked = s.at("blocked");
  if (!s.at("last_price").is_null() && IsTouched(item, s.at("last_price")) &&
      std::find(blocked.begin(), blocked.end(), item) == blocked.end())
    blocked.push_back(item);
}
inline void ApplyQuote(json& s, int cents, const std::string& time) {
  if (cents <= 0) throw std::invalid_argument("Invalid quote.");
  if (time <= s.at("last_time").get<std::string>()) return;
  auto& blocked = s.at("blocked");
  blocked.erase(
      std::remove_if(blocked.begin(), blocked.end(),
                     [&](const json& o) { return !IsTouched(o, cents); }),
      blocked.end());
  auto version = s.at("version").get<std::int64_t>();
  for (auto o : s.at("orders")) {
    if (s.at("last_time") == "" || !IsTouched(o, cents)) continue;
    if (std::any_of(blocked.begin(), blocked.end(), [&](const json& b) {
          return b.at("side") == o.at("side") && b.at("level") == o.at("level");
        }))
      continue;
    o["id"] = std::to_string(s.at("trades").size() + 1);
    o["time"] = time;
    o["status"] = "simulated";
    o["version"] = version;
    s.at("trades").push_back(std::move(o));
  }
  s["last_time"] = time;
  s["last_price"] = cents;
  if (version != 1) RebuildOrders(s);
  s["version"] = version + 1;
}
inline void CorrectTrade(json& s, const json& in) {
  std::string status = in.at("status"), side = in.at("side");
  if ((status != "confirmed" && status != "missed") ||
      (side != "buy" && side != "sell"))
    throw std::invalid_argument("Invalid trade side or status.");
  int level = ReadInteger(in, "level"), price = ReadInteger(in, "price"),
      qty = ReadInteger(in, "quantity"), step = s.at("config").at("step");
  if (level % step || level < s.at("config").at("lower").get<int>() ||
      level > s.at("config").at("upper").get<int>() - step)
    throw std::invalid_argument("Select a valid buy level.");
  auto& trades = s.at("trades");
  auto it = trades.end();
  if (in.contains("id")) {
    it = std::find_if(trades.begin(), trades.end(),
                      [&](const json& t) { return t.at("id") == in.at("id"); });
    if (it == trades.end() || it->at("status") == "void")
      throw std::invalid_argument("This trade is no longer active.");
  } else if (status == "missed")
    throw std::invalid_argument("Select the trade to mark as missed.");
  auto version = s.at("version").get<std::int64_t>();
  json updated = {{"side", side},    {"status", status}, {"level", level},
                  {"quantity", qty}, {"price", price},   {"version", version}};
  if (it == trades.end()) {
    updated["id"] = std::to_string(trades.size() + 1);
    updated["time"] = in.at("time");
    trades.push_back(updated);
  } else {
    auto prior = *it;
    updated["id"] = prior.at("id");
    updated["time"] = in.value("time", prior.at("time").get<std::string>());
    if (status != prior.at("status") || price != prior.at("price").get<int>() ||
        updated.at("time") != prior.at("time") ||
        qty != prior.at("quantity").get<int>() ||
        level != prior.at("level").get<int>() || side != prior.at("side")) {
      s.at("history").push_back(prior);
      if (status == "missed" || qty != prior.at("quantity").get<int>() ||
          level != prior.at("level").get<int>() || side != prior.at("side")) {
        BlockLevel(s, prior);
        for (auto next = std::next(it); next != trades.end(); ++next) {
          if (next->at("level") == prior.at("level") &&
              next->at("status") == "simulated") {
            s.at("history").push_back(*next);
            (*next)["status"] = "void";
          }
        }
      }
    }
    *it = updated;
  }
  s["version"] = version + 1;
  RebuildOrders(s);
}
}
