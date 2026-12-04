#ifndef GRIDWEAVER_ASHARE_BACKEND_ENGINE_HPP_
#define GRIDWEAVER_ASHARE_BACKEND_ENGINE_HPP_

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
#include <utility>

namespace ash {
using Json = nlohmann::json;

inline int ReadInteger(const Json& object, const char* key, int minimum = 1) {
  const auto& value = object.at(key);
  if (!value.is_number_integer() || value < minimum ||
      value > std::numeric_limits<int>::max()) {
    throw std::invalid_argument(std::string("Integer out of range: ") + key);
  }
  return value.get<int>();
}

inline void RebuildOrders(Json& strategy) {
  const auto& config = strategy.at("config");
  int step = config.at("step");
  int lower = config.at("lower");
  int upper = config.at("upper");
  int size = config.at("quantity");
  int levels = config.at("levels");
  int price = strategy.at("last_price").is_null()
                  ? config.at("anchor").get<int>()
                  : strategy.at("last_price").get<int>();

  std::map<int, std::int64_t> held;
  std::int64_t confirmed = config.at("initial");
  std::int64_t estimated = confirmed;
  for (auto& trade : strategy.at("trades")) {
    trade["unmatched"] = false;
    if (trade.at("status") != "simulated" &&
        trade.at("status") != "confirmed") {
      continue;
    }
    int level = trade.at("level");
    int quantity = trade.at("quantity");
    auto change = trade.at("side") == "buy" ? quantity : -quantity;
    estimated += change;
    if (trade.at("status") == "confirmed") {
      confirmed += change;
    }
    held[level] += change;
    trade["unmatched"] = held[level] < 0 || held[level] > size;
  }
  strategy["confirmed"] = confirmed;
  strategy["estimated"] = estimated;

  std::set<int, std::greater<int>> targets;
  int aligned = price - price % step;
  for (int i = 1; i <= levels; ++i) {
    std::int64_t level_price = static_cast<std::int64_t>(aligned) -
                               static_cast<std::int64_t>(i) * step;
    if (level_price < lower) {
      break;
    }
    if (level_price + step <= upper) {
      targets.insert(static_cast<int>(level_price));
    }
  }
  for (auto [level_price, held_quantity] : held) {
    if (held_quantity != 0) {
      targets.insert(level_price);
    }
  }
  for (const auto& entry : strategy.at("blocked")) {
    targets.insert(entry.at("level").get<int>());
  }

  Json orders = Json::array();
  for (auto level : targets) {
    auto quantity = held[level];
    if (quantity < 0 || quantity > size) {
      continue;
    }
    auto add = [&](const char* side, int limit, std::int64_t amount) {
      if (amount > 0) {
        orders.push_back({{"side", side},
                          {"level", level},
                          {"price", limit},
                          {"quantity", amount}});
      }
    };
    add("buy", level, size - quantity);
    add("sell", level + step, quantity);
  }
  strategy["orders"] = std::move(orders);
}

inline Json CreateStrategy(Json config) {
  auto symbol = config.at("symbol").get<std::string>();
  if (symbol.size() == 6) {
    symbol = (symbol.front() == '6' ? "sh" : "sz") + symbol;
  }
  if (!std::regex_match(symbol, std::regex("(sh6[0-9]{5}|sz[03][0-9]{5})"))) {
    throw std::invalid_argument("Enter a Shanghai or Shenzhen A-share symbol.");
  }
  config["symbol"] = symbol;

  int lower = ReadInteger(config, "lower");
  int upper = ReadInteger(config, "upper");
  int step = ReadInteger(config, "step");
  int anchor = ReadInteger(config, "anchor");
  int quantity = ReadInteger(config, "quantity");
  int levels = ReadInteger(config, "levels");
  ReadInteger(config, "initial", 0);
  if (anchor < lower || anchor > upper || upper - lower < step ||
      quantity % 100 || levels > 100) {
    throw std::invalid_argument(
        "Check the price range, whole-lot quantity, and number of levels "
        "(maximum 100).");
  }

  Json strategy = {{"config", config},        {"last_price", nullptr},
                   {"last_time", ""},         {"version", 1},
                   {"trades", Json::array()}, {"history", Json::array()},
                   {"blocked", Json::array()}};
  RebuildOrders(strategy);
  return strategy;
}

inline bool IsTouched(const Json& order, int price) {
  return order.at("side") == "buy" ? price <= order.at("price").get<int>()
                                   : price >= order.at("price").get<int>();
}

inline void BlockLevel(Json& strategy, const Json& trade) {
  int level_price = trade.at("level");
  std::string side = trade.at("side");
  int limit = side == "buy"
                  ? level_price
                  : level_price + strategy.at("config").at("step").get<int>();
  Json item = {{"level", level_price}, {"price", limit}, {"side", side}};

  auto& blocked = strategy.at("blocked");
  if (!strategy.at("last_price").is_null() &&
      IsTouched(item, strategy.at("last_price")) &&
      std::find(blocked.begin(), blocked.end(), item) == blocked.end()) {
    blocked.push_back(item);
  }
}

inline void ApplyQuote(Json& strategy, int cents, const std::string& time) {
  if (cents <= 0) {
    throw std::invalid_argument("Invalid quote.");
  }
  if (time <= strategy.at("last_time").get<std::string>()) {
    return;
  }

  auto& blocked = strategy.at("blocked");
  blocked.erase(std::remove_if(blocked.begin(), blocked.end(),
                               [&](const Json& order) {
                                 return !IsTouched(order, cents);
                               }),
                blocked.end());

  auto version = strategy.at("version").get<std::int64_t>();
  for (auto order : strategy.at("orders")) {
    if (strategy.at("last_time") == "" || !IsTouched(order, cents)) {
      continue;
    }
    if (std::any_of(blocked.begin(), blocked.end(),
                    [&](const Json& blocked_order) {
                      return blocked_order.at("side") == order.at("side") &&
                             blocked_order.at("level") == order.at("level");
                    })) {
      continue;
    }
    order["id"] = std::to_string(strategy.at("trades").size() + 1);
    order["time"] = time;
    order["status"] = "simulated";
    order["version"] = version;
    strategy.at("trades").push_back(std::move(order));
  }

  strategy["last_time"] = time;
  strategy["last_price"] = cents;
  if (version != 1) {
    RebuildOrders(strategy);
  }

  strategy["version"] = version + 1;
}

inline void CorrectTrade(Json& strategy, const Json& input) {
  std::string status = input.at("status");
  std::string side = input.at("side");
  if ((status != "confirmed" && status != "missed") ||
      (side != "buy" && side != "sell")) {
    throw std::invalid_argument("Invalid trade side or status.");
  }
  int level = ReadInteger(input, "level");
  int price = ReadInteger(input, "price");
  int quantity = ReadInteger(input, "quantity");
  int step = strategy.at("config").at("step");
  if (level % step || level < strategy.at("config").at("lower").get<int>() ||
      level > strategy.at("config").at("upper").get<int>() - step) {
    throw std::invalid_argument("Select a valid buy level.");
  }

  auto& trades = strategy.at("trades");
  auto it = trades.end();
  if (input.contains("id")) {
    it = std::find_if(trades.begin(), trades.end(), [&](const Json& trade) {
      return trade.at("id") == input.at("id");
    });
    if (it == trades.end() || it->at("status") == "void") {
      throw std::invalid_argument("This trade is no longer active.");
    }
  } else if (status == "missed") {
    throw std::invalid_argument("Select the trade to mark as missed.");
  }

  auto version = strategy.at("version").get<std::int64_t>();
  Json updated = {{"side", side},   {"status", status},
                  {"level", level}, {"quantity", quantity},
                  {"price", price}, {"version", version}};
  if (it == trades.end()) {
    updated["id"] = std::to_string(trades.size() + 1);
    updated["time"] = input.at("time");
    trades.push_back(updated);
  } else {
    auto prior = *it;
    updated["id"] = prior.at("id");
    updated["time"] = input.value("time", prior.at("time").get<std::string>());
    if (status != prior.at("status") || price != prior.at("price").get<int>() ||
        updated.at("time") != prior.at("time") ||
        quantity != prior.at("quantity").get<int>() ||
        level != prior.at("level").get<int>() || side != prior.at("side")) {
      strategy.at("history").push_back(prior);
      if (status == "missed" || quantity != prior.at("quantity").get<int>() ||
          level != prior.at("level").get<int>() || side != prior.at("side")) {
        BlockLevel(strategy, prior);
        for (auto next = std::next(it); next != trades.end(); ++next) {
          if (next->at("level") == prior.at("level") &&
              next->at("status") == "simulated") {
            strategy.at("history").push_back(*next);
            (*next)["status"] = "void";
          }
        }
      }
    }
    *it = updated;
  }

  strategy["version"] = version + 1;
  RebuildOrders(strategy);
}
}

#endif
