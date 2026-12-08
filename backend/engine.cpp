#include "engine.h"

#include <algorithm>
#include <cstdint>
#include <ctime>
#include <limits>
#include <map>
#include <regex>
#include <stdexcept>
#include <utility>

#include "logger.h"
#include "market.h"

namespace ash {

static int ReadInteger(const Json& object, const char* key, int minimum = 1) {
  const auto& value = object.at(key);
  if (!value.is_number_integer() || value < minimum ||
      value > std::numeric_limits<int>::max()) {
    throw std::invalid_argument(std::string("Integer out of range: ") + key);
  }
  return value.get<int>();
}

static std::string TradeDay(const std::string& time) {
  if (time.size() >= 20 && time[4] == '-' && time.back() == 'Z') {
    // Older web clients stored edited fill times in UTC ISO format.
    std::tm date{};
    date.tm_year = std::stoi(time.substr(0, 4)) - 1900;
    date.tm_mon = std::stoi(time.substr(5, 2)) - 1;
    date.tm_mday =
        std::stoi(time.substr(8, 2)) + (std::stoi(time.substr(11, 2)) >= 16);
    date.tm_hour = 12;
    date.tm_isdst = -1;
    if (std::mktime(&date) == -1) {
      throw std::invalid_argument("Invalid fill time.");
    }
    char day[9];
    if (!std::strftime(day, sizeof(day), "%Y%m%d", &date)) {
      throw std::invalid_argument("Invalid fill date.");
    }
    return day;
  }
  return time.substr(0, 8);
}

static void RebuildOrders(Json& strategy) {
  const auto& config = strategy.at("config");
  int step = config.at("step");
  int lower = config.at("lower");
  int upper = config.at("upper");
  int size = config.at("quantity");
  int levels = config.at("levels");
  auto day = TradeDay(strategy.at("last_time"));
  std::int64_t confirmed = config.at("initial");
  std::int64_t estimated = confirmed;
  std::int64_t locked = 0;
  int simulated_count = 0;
  int confirmed_count = 0;
  for (auto& trade : strategy.at("trades")) {
    trade.erase("unmatched");
    if (trade.at("status") != "simulated" &&
        trade.at("status") != "confirmed") {
      continue;
    }
    int quantity = trade.at("quantity");
    auto change = trade.at("side") == "buy" ? quantity : -quantity;
    estimated += change;
    if (trade.at("status") == "confirmed") {
      confirmed += change;
      confirmed_count++;
    } else if (trade.at("status") == "simulated") {
      simulated_count++;
    }
#ifndef GRIDWEAVER_ASHARE_MARKET_TEST
    if (change > 0 && TradeDay(trade.at("time")) >= day) {
      locked += change;
    }
#endif
  }
  strategy["confirmed"] = confirmed;
  strategy["estimated"] = estimated;

  auto available = std::max<std::int64_t>(0, estimated - locked);
  strategy["sellable"] = available;
  auto& orders = strategy["orders"] = Json::array();

  LOG_DEBUG() << "RebuildOrders initial=" << config.at("initial") << " confirmed=" << confirmed
              << " estimated=" << estimated << " locked=" << locked << " sellable=" << available
              << " simulated_trades=" << simulated_count << " confirmed_trades=" << confirmed_count;

  if (strategy.at("last_price").is_null()) {
    LOG_DEBUG() << "RebuildOrders skipped: no last_price";
    return;
  }
  int price = strategy.at("last_price");
  std::int64_t below = (price - 1) / step * step - step;
  std::int64_t above = static_cast<std::int64_t>(price / step) * step + step;
  int buy_orders = 0;
  int sell_orders = 0;
  for (int i = 0; i < levels; ++i, below -= step, above += step) {
    if (below >= lower && below + step <= upper) {
      orders.push_back({{"side", "buy"},
                        {"price", below},
                        {"level", below + step},
                        {"quantity", size}});
      buy_orders++;
      LOG_TRACE() << "RebuildOrders buy order level=" << i << " price=" << below << " level=" << (below + step) << " quantity=" << size;
    }
    if (above <= upper && above >= lower + step && available > 0) {
      auto quantity = std::min<std::int64_t>(available, size);
      orders.push_back({{"side", "sell"},
                        {"price", above},
                        {"level", above - step},
                        {"quantity", quantity}});
      sell_orders++;
      available -= quantity;
      LOG_TRACE() << "RebuildOrders sell order level=" << i << " price=" << above << " level=" << (above - step) << " quantity=" << quantity << " available_left=" << available;
    }
  }
  LOG_INFO() << "RebuildOrders completed price=" << price << " step=" << step
             << " buy_orders=" << buy_orders << " sell_orders=" << sell_orders
             << " total_orders=" << orders.size();
}

void UpgradeStrategy(Json& strategy) {
  if (strategy.at("config").erase("anchor")) {
    RebuildOrders(strategy);
  }
  if (!strategy.contains("slots")) {
    strategy["slots"] = Json::object();
  }
  if (!strategy.contains("entry_count")) {
    strategy["entry_count"] = 0;
  }
  if (!strategy.contains("tp_count")) {
    strategy["tp_count"] = 0;
  }
}

static Json ValidateConfig(Json config) {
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
  config.erase("anchor");
  int quantity = ReadInteger(config, "quantity");
  int levels = ReadInteger(config, "levels");
  ReadInteger(config, "initial", 0);
  if (upper - lower < step || quantity % 100 || levels > 5 ||
      quantity > std::numeric_limits<int>::max() / levels) {
    throw std::invalid_argument(
        "Check the price range, whole-lot quantity, and number of levels "
        "(1 to 5).");
  }

  return config;
}

void UpdateConfig(Json& strategy, Json config) {
  config = ValidateConfig(std::move(config));
  if (config.at("symbol") != strategy.at("config").at("symbol")) {
    throw std::invalid_argument("The stock symbol cannot be changed.");
  }
  if (config == strategy.at("config")) {
    return;
  }
  if (config.at("step") != strategy.at("config").at("step")) {
    strategy["blocked"] = Json::array();
  }
  strategy["config"] = std::move(config);
  RebuildOrders(strategy);
  strategy["version"] = strategy.at("version").get<std::int64_t>() + 1;
}

Json CreateStrategy(Json config) {
  Json strategy = {{"config", ValidateConfig(std::move(config))},
                   {"last_price", nullptr},
                   {"last_time", ""},
                   {"version", 1},
                   {"trades", Json::array()},
                   {"history", Json::array()},
                   {"blocked", Json::array()},
                   {"slots", Json::object()},
                   {"entry_count", 0},
                   {"tp_count", 0}};
  RebuildOrders(strategy);
  return strategy;
}

static bool IsTouched(const Json& order, int price) {
  return order.at("side") == "buy" ? price <= order.at("price").get<int>()
                                   : price > order.at("price").get<int>();
}

static void RearmNearbyAlert(Json& strategy, const Json& trade) {
  if (!strategy.contains("nearby_alerts") ||
      trade.value("kind", "") == "market") {
    return;
  }
  auto level = trade.at("level").get<std::int64_t>();
  auto buy = trade.at("side") == "buy";
  auto price =
      buy ? level + strategy.at("config").at("step").get<int>() : level;
  strategy.at("nearby_alerts")
      .erase(std::string(buy ? "sell" : "buy") + std::to_string(price));
}

static void BlockLevel(Json& strategy, const Json& trade) {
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
    LOG_INFO() << "BlockLevel added side=" << side << " level=" << level_price
               << " price=" << limit << " current_price=" << strategy.at("last_price")
               << " total_blocked=" << blocked.size();
  }
}

void ApplyQuote(Json& strategy, int cents, const std::string& time) {
  if (cents <= 0) {
    throw std::invalid_argument("Invalid quote.");
  }
  if (time <= strategy.at("last_time").get<std::string>()) {
    return;
  }
  bool legacy = strategy.at("config").contains("anchor");
  UpgradeStrategy(strategy);

  auto& blocked = strategy.at("blocked");
  int blocked_before = blocked.size();
  blocked.erase(std::remove_if(blocked.begin(), blocked.end(),
                               [&](const Json& order) {
                                 return !IsTouched(order, cents);
                               }),
                blocked.end());
  if (blocked_before != blocked.size()) {
    LOG_INFO() << "ApplyQuote unblocked levels price=" << cents
               << " blocked_before=" << blocked_before << " blocked_after=" << blocked.size();
  }

  std::map<int, std::int64_t> level_positions;
  for (const auto& trade : strategy.at("trades")) {
    if (trade.at("status") != "confirmed" && trade.at("status") != "simulated") {
      continue;
    }
    int level = trade.at("level");
    int quantity = trade.at("quantity");
    if (trade.at("side") == "buy") {
      level_positions[level] += quantity;
    } else {
      level_positions[level] -= quantity;
    }
  }

  auto initial = strategy.at("config").at("initial").get<std::int64_t>();
  std::int64_t total_level_holdings = 0;
  for (const auto& [level, qty] : level_positions) {
    total_level_holdings += qty;
  }
  std::int64_t unassigned_holdings = std::max<std::int64_t>(0, strategy.at("estimated").get<std::int64_t>() - total_level_holdings);

  LOG_DEBUG() << "ApplyQuote level_positions count=" << level_positions.size()
              << " total_level_holdings=" << total_level_holdings
              << " unassigned_holdings=" << unassigned_holdings;

  auto& slots = strategy["slots"];
  if (!slots.is_object()) {
    slots = Json::object();
  }

  auto version = strategy.at("version").get<std::int64_t>();
  int simulated_fills = 0;
  int skipped_not_touched = 0;
  int skipped_blocked = 0;
  int skipped_no_position = 0;
  for (auto order : strategy.at("orders")) {
    if (!IsTouched(order, cents)) {
      skipped_not_touched++;
      continue;
    }
    if (!legacy && strategy.at("last_time") != "") {
      if (std::any_of(blocked.begin(), blocked.end(),
                      [&](const Json& blocked_order) {
                        return blocked_order.at("side") == order.at("side") &&
                               blocked_order.at("level") == order.at("level");
                      })) {
        skipped_blocked++;
        LOG_DEBUG() << "ApplyQuote order blocked side=" << order.at("side")
                    << " level=" << order.at("level") << " price=" << order.at("price");
        continue;
      }

      if (order.at("side") == "sell") {
        int level = order.at("level");
        std::string level_key = std::to_string(level);
        std::string slot_status = slots.value(level_key, "idle");

        if (slot_status != "filled") {
          skipped_no_position++;
          LOG_DEBUG() << "ApplyQuote sell order skipped: slot not filled at level=" << level
                      << " price=" << order.at("price") << " slot_status=" << slot_status;
          continue;
        }

        slots[level_key] = "idle";
        strategy["tp_count"] = strategy.at("tp_count").get<int>() + 1;
        LOG_INFO() << "ApplyQuote slot reset to idle level=" << level << " after TP fill"
                   << " tp_count=" << strategy.at("tp_count");
      } else if (order.at("side") == "buy") {
        int level = order.at("level");
        std::string level_key = std::to_string(level);
        std::string slot_status = slots.value(level_key, "idle");

        if (slot_status == "filled") {
          skipped_no_position++;
          LOG_DEBUG() << "ApplyQuote buy order skipped: slot already filled at level=" << level
                      << " price=" << order.at("price") << " slot_status=" << slot_status;
          continue;
        }

        slots[level_key] = "filled";
        strategy["entry_count"] = strategy.at("entry_count").get<int>() + 1;
        LOG_INFO() << "ApplyQuote slot set to filled level=" << level << " after entry fill"
                   << " entry_count=" << strategy.at("entry_count");
      }
    }

    order["id"] = std::to_string(strategy.at("trades").size() + 1);
    order["time"] = time;
    order["status"] = "simulated";
    order["version"] = version;
    RearmNearbyAlert(strategy, order);
    LOG_INFO() << "[GRID_FILL] Simulated fill side=" << order.at("side").get<std::string>()
               << " price_cents=" << order.at("price").get<int>()
               << " quantity=" << order.at("quantity").get<int>()
               << " level=" << order.at("level").get<int>() << " time=" << time;
    strategy.at("trades").push_back(std::move(order));
    simulated_fills++;
  }
  LOG_INFO() << "ApplyQuote fill check orders=" << strategy.at("orders").size()
             << " simulated_fills=" << simulated_fills << " skipped_not_touched=" << skipped_not_touched
             << " skipped_blocked=" << skipped_blocked << " skipped_no_position=" << skipped_no_position;

  strategy["last_time"] = time;
  strategy["last_price"] = cents;
  RebuildOrders(strategy);
  const auto& config = strategy.at("config");
  int batch = config.at("levels").get<int>() * config.at("quantity").get<int>();
  int step = config.at("step");
  int level = cents - cents % step;
  if (level >= config.at("lower").get<int>() &&
      level <= config.at("upper").get<int>() - step &&
      strategy.at("estimated").get<std::int64_t>() < 2LL * batch) {
    strategy.at("trades").push_back(
        {{"kind", "market"},
         {"side", "buy"},
         {"level", level},
         {"price", cents},
         {"quantity", batch},
         {"time", time},
         {"version", version},
         {"status", "simulated"},
         {"id", std::to_string(strategy.at("trades").size() + 1)}});
    RebuildOrders(strategy);
    LOG_NOTICE() << "Market replenishment triggered price_cents=" << cents
                 << " quantity=" << batch << " level=" << level << " time=" << time;
  }

  strategy["version"] = version + 1;
  LOG_DEBUG() << "Quote applied price_cents=" << cents << " time=" << time
              << " simulated_fills=" << simulated_fills << " new_version=" << (version + 1)
              << " entry_count=" << strategy.at("entry_count")
              << " tp_count=" << strategy.at("tp_count");
}

void CorrectTrade(Json& strategy, const Json& input) {
  UpgradeStrategy(strategy);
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
  auto validLevel = [&](int value) {
    return value % step == 0 &&
           value >= strategy.at("config").at("lower").get<int>() &&
           value <= strategy.at("config").at("upper").get<int>() - step;
  };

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

  if (!validLevel(level) && (it == trades.end() || it->at("level") != level)) {
    throw std::invalid_argument("Select a valid buy level.");
  }

  auto version = strategy.at("version").get<std::int64_t>();
  Json updated = {{"side", side},   {"status", status},
                  {"level", level}, {"quantity", quantity},
                  {"price", price}, {"version", version}};
  bool rearm = status == "confirmed";
  if (it == trades.end()) {
    updated["id"] = std::to_string(trades.size() + 1);
    updated["time"] = input.at("time");
    trades.push_back(updated);
    LOG_NOTICE() << "[GRID_FILL] Trade created side=" << side << " status=" << status
                 << " price_cents=" << price << " quantity=" << quantity << " level=" << level;
  } else {
    auto prior = *it;
    if ((prior.at("status") == "simulated" ||
         prior.at("status") == "confirmed") &&
        prior.at("side") == side && prior.at("level") == level) {
      rearm = false;
    }
    if (prior.contains("kind")) {
      updated["kind"] = prior.at("kind");
    }
    updated["id"] = prior.at("id");
    updated["time"] = input.value("time", prior.at("time").get<std::string>());
    if (status != prior.at("status") || price != prior.at("price").get<int>() ||
        updated.at("time") != prior.at("time") ||
        quantity != prior.at("quantity").get<int>() ||
        level != prior.at("level").get<int>() || side != prior.at("side")) {
      strategy.at("history").push_back(prior);
      if (status == "missed" || quantity != prior.at("quantity").get<int>() ||
          level != prior.at("level").get<int>() || side != prior.at("side")) {
        if (prior.value("kind", "") != "market" &&
            validLevel(prior.at("level"))) {
          BlockLevel(strategy, prior);
        }
      }
      LOG_NOTICE() << "[GRID_FILL] Trade updated id=" << updated.at("id") << " side=" << side
                   << " status=" << status << " price_cents=" << price
                   << " quantity=" << quantity << " level=" << level;
    }
    *it = updated;
  }

  if (rearm) {
    RearmNearbyAlert(strategy, updated);
  }
  strategy["version"] = version + 1;
  RebuildOrders(strategy);
  LOG_DEBUG() << "Trade corrected new_version=" << (version + 1);
}

}  // namespace ash
