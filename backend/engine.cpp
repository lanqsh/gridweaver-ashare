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

static void RebuildOrders(Json& strategy, int auction_open = 0) {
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
  int entries = 0;
  int tps = 0;
  std::map<std::int64_t, std::int64_t> positions;
  for (auto& trade : strategy.at("trades")) {
    trade.erase("unmatched");
    if (trade.at("status") != "simulated" &&
        trade.at("status") != "confirmed") {
      continue;
    }
    int quantity = trade.at("quantity");
    auto change = trade.at("side") == "buy" ? quantity : -quantity;
    auto level = trade.at("level").get<std::int64_t>();
    if (trade.value("kind", "") == "market" && change > 0) {
      int lot = trade.at("allocation_quantity");
      int spacing = trade.at("allocation_step");
      int count = trade.at("allocation_levels");
      int remaining = quantity;
      for (int i = 0; i < count && remaining > 0; ++i, level += spacing) {
        int allocated = std::min(remaining, lot);
        positions[level] += allocated;
        remaining -= allocated;
      }
    } else {
      positions[level] = std::max<std::int64_t>(0, positions[level] + change);
      if (trade.value("kind", "") != "market") {
        if (change > 0) {
          ++entries;
        } else {
          ++tps;
        }
      }
    }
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
  strategy["entry_count"] = entries;
  strategy["tp_count"] = tps;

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
  std::int64_t below = (price - 1) / step * step;
  std::int64_t above = static_cast<std::int64_t>(price / step) * step + step;
  int buy_orders = 0;
  int sell_orders = 0;
  std::int64_t count = levels;
  if (auction_open != 0) {
    below = std::min<std::int64_t>(below, (upper - step) / step * step);
    auto first_sell = ((static_cast<std::int64_t>(lower) - 1) / step + 2) * step;
    above = std::max(above, first_sell);
    auto distance = auction_open < price
                        ? below - std::max(lower, auction_open)
                        : std::min(upper, auction_open) - above;
    count = distance < 0 ? 0 : distance / step + 1;
  }
  for (std::int64_t i = 0; i < count; ++i, below -= step, above += step) {
    if ((!auction_open || auction_open < price) && below >= lower &&
        below + step <= upper && positions[below] <= 0) {
      orders.push_back({{"side", "buy"},
                        {"price", below},
                        {"level", below},
                        {"quantity", size}});
      buy_orders++;
      LOG_TRACE() << "RebuildOrders buy order price=" << below
                  << " level=" << below << " quantity=" << size;
    }
    if (auction_open && auction_open <= price) {
      continue;
    }
    auto held = positions[above - step];
    if (above <= upper && above - step >= lower && available > 0 && held > 0) {
      auto quantity = std::min<std::int64_t>({available, size, held});
      orders.push_back({{"side", "sell"},
                        {"price", above},
                        {"level", above - step},
                        {"quantity", quantity}});
      sell_orders++;
      available -= quantity;
      LOG_TRACE() << "RebuildOrders sell order price=" << above << " level=" << (above - step) << " quantity=" << quantity << " available_left=" << available;
    }
  }
  LOG_INFO() << "RebuildOrders completed price=" << price << " step=" << step
             << " buy_orders=" << buy_orders << " sell_orders=" << sell_orders
             << " total_orders=" << orders.size();
}

void UpgradeStrategy(Json& strategy) {
  if (!strategy.contains("grid_inventory_version")) {
    auto& config = strategy.at("config");
    config.erase("anchor");
    for (auto& trade : strategy.at("trades")) {
      if (trade.value("kind", "") == "market") {
        trade["allocation_step"] = config.at("step");
        trade["allocation_quantity"] = config.at("quantity");
        trade["allocation_levels"] = config.at("levels");
      }
    }
    strategy.erase("slots");
    strategy["grid_inventory_version"] = 1;
    RebuildOrders(strategy);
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
  UpgradeStrategy(strategy);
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
                   {"grid_inventory_version", 1},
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

static void FillOrders(Json& strategy, int cents, const std::string& time,
                       bool auction) {
  auto& blocked = strategy.at("blocked");
  int blocked_before = blocked.size();
  blocked.erase(std::remove_if(blocked.begin(), blocked.end(),
                               [&](const Json& order) {
                                 if (auction && order.at("side") == "sell") {
                                   return cents < order.at("price").get<int>();
                                 }
                                 return !IsTouched(order, cents);
                               }),
                blocked.end());
  if (blocked_before != blocked.size()) {
    LOG_INFO() << "ApplyQuote unblocked levels price=" << cents
               << " blocked_before=" << blocked_before << " blocked_after=" << blocked.size();
  }

  auto version = strategy.at("version").get<std::int64_t>();
  int simulated_fills = 0;
  int skipped_not_touched = 0;
  int skipped_blocked = 0;
  int skipped_duplicate = 0;
  auto& trades = strategy.at("trades");
  for (auto order : strategy.at("orders")) {
    if (!auction && !IsTouched(order, cents)) {
      skipped_not_touched++;
      continue;
    }
    if (std::any_of(blocked.begin(), blocked.end(), [&](const Json& item) {
          return item.at("side") == order.at("side") &&
                 item.at("level") == order.at("level");
        })) {
      skipped_blocked++;
      LOG_DEBUG() << "ApplyQuote order blocked side=" << order.at("side")
                  << " level=" << order.at("level")
                  << " price=" << order.at("price");
      continue;
    }

    bool duplicate = std::any_of(trades.begin(), trades.end(), [&](const Json& trade) {
      return trade.at("status") == "simulated" &&
             trade.at("side") == order.at("side") &&
             trade.at("level") == order.at("level");
    });
    if (duplicate) {
      skipped_duplicate++;
      LOG_DEBUG() << "ApplyQuote order duplicate side=" << order.at("side")
                  << " level=" << order.at("level")
                  << " price=" << order.at("price");
      continue;
    }

    order["id"] = std::to_string(trades.size() + 1);
    order["time"] = time;
    order["status"] = "simulated";
    order["version"] = version;
    if (auction) {
      order["kind"] = "auction";
      order["price"] = cents;
    }
    RearmNearbyAlert(strategy, order);
    LOG_INFO() << "[GRID_FILL] Simulated fill side=" << order.at("side").get<std::string>()
               << " price_cents=" << order.at("price").get<int>()
               << " quantity=" << order.at("quantity").get<int>()
               << " level=" << order.at("level").get<int>() << " time=" << time;
    trades.push_back(std::move(order));
    simulated_fills++;
  }
  LOG_INFO() << "ApplyQuote fill check orders=" << strategy.at("orders").size()
             << " simulated_fills=" << simulated_fills << " skipped_not_touched=" << skipped_not_touched
             << " skipped_blocked=" << skipped_blocked << " skipped_duplicate=" << skipped_duplicate;
}

void ApplyQuote(Json& strategy, int cents, const std::string& time,
                int previous_close, int open) {
  if (cents <= 0) {
    throw std::invalid_argument("Invalid quote.");
  }
  if (time <= strategy.at("last_time").get<std::string>()) {
    return;
  }
  UpgradeStrategy(strategy);
  if (open > 0 && previous_close > 0 && !strategy.at("last_price").is_null()) {
    auto auction_time = TradeDay(time) + "092500";
    strategy["last_time"] = auction_time;
    strategy["last_price"] = previous_close;
    RebuildOrders(strategy, open);
    FillOrders(strategy, open, auction_time, true);
    strategy["last_price"] = open;
    RebuildOrders(strategy);
  }
  FillOrders(strategy, cents, time, false);
  auto version = strategy.at("version").get<std::int64_t>();

  strategy["last_time"] = time;
  strategy["last_price"] = cents;
  RebuildOrders(strategy);
  const auto& config = strategy.at("config");
  int levels = config.at("levels");
  int lot = config.at("quantity");
  int upper = config.at("upper");
  int step = config.at("step");
  int level = cents - cents % step;
  int allocation_levels = std::min(levels, (upper - level) / step);
  if (level >= config.at("lower").get<int>() &&
      allocation_levels > 0 &&
      strategy.at("estimated").get<std::int64_t>() < 2LL * levels * lot) {
    int quantity = allocation_levels * lot;
    strategy.at("trades").push_back(
        {{"kind", "market"},
         {"allocation_step", step},
         {"allocation_quantity", lot},
         {"allocation_levels", allocation_levels},
         {"side", "buy"},
         {"level", level},
         {"price", cents},
         {"quantity", quantity},
         {"time", time},
         {"version", version},
         {"status", "simulated"},
         {"id", std::to_string(strategy.at("trades").size() + 1)}});
    RebuildOrders(strategy);
    LOG_NOTICE() << "Market replenishment triggered price_cents=" << cents
                 << " quantity=" << quantity << " level=" << level
                 << " time=" << time;
  }

  strategy["version"] = version + 1;
  LOG_DEBUG() << "Quote applied price_cents=" << cents << " time=" << time
              << " new_version=" << (version + 1)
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
      if (prior.at("kind") == "market") {
        for (auto key : {"allocation_step", "allocation_quantity",
                         "allocation_levels"}) {
          updated[key] = prior.at(key);
        }
      }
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
