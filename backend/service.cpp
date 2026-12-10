#include "service.h"

#include <algorithm>
#include <iomanip>
#include <map>
#include <numeric>
#include <sstream>
#include <utility>
#include <vector>

#include "logger.h"

static std::string FormatYuan(int cents) {
  std::ostringstream out;
  out << cents / 100 << '.' << std::setw(2) << std::setfill('0') << cents % 100;
  return out.str();
}

static std::string FormatOrder(const Json& order) {
  int qty = order.at("quantity");
  return std::string(order.at("side") == "buy" ? "Buy " : "Sell ") +
         FormatYuan(order.at("price")) + " CNY × " + std::to_string(qty) +
         " shares" +
         (qty % 100 ? " (odd lot; verify the tradable quantity)" : "");
}

static std::vector<const Json*> SortOrders(const Json& orders) {
  std::vector<const Json*> sorted;
  sorted.reserve(orders.size());
  for (const auto& order : orders) {
    sorted.push_back(&order);
  }
  std::stable_sort(sorted.begin(), sorted.end(), [](const Json* left,
                                                     const Json* right) {
    return left->at("price").get<int>() > right->at("price").get<int>();
  });
  return sorted;
}

Service::Service(const char* path) : db_manager_(path) { LoadStrategies(); }

DbManager& Service::db_manager() { return db_manager_; }

std::mutex& Service::mutex() { return mutex_; }

void Service::LoadStrategies() {
  auto strategies = db_manager_.ListStrategies(-1);
  std::lock_guard lock(mutex_);
  strategy_groups_.clear();
  for (const auto& strategy : strategies) {
    auto id = strategy.at("id").get<std::int64_t>();
    auto symbol = strategy.at("config").at("symbol").get<std::string>();
    strategy_groups_[symbol].push_back(id);
  }
  LOG_INFO() << "Loaded strategies: " << strategy_groups_.size() << " symbols, "
             << std::accumulate(strategy_groups_.begin(), strategy_groups_.end(), 0,
                                [](int sum, const auto& p) { return sum + p.second.size(); })
             << " total strategies";
}

void Service::AddStrategy(std::int64_t id, const std::string& symbol) {
  LOG_DEBUG() << "[LOCK] Service::AddStrategy acquiring mutex id=" << id << " symbol=" << symbol;
  std::lock_guard lock(mutex_);
  LOG_DEBUG() << "[LOCK] Service::AddStrategy mutex acquired id=" << id;
  strategy_groups_[symbol].push_back(id);
  LOG_DEBUG() << "[LOCK] Service::AddStrategy releasing mutex id=" << id;
}

void Service::RemoveStrategy(std::int64_t id) {
  LOG_DEBUG() << "[LOCK] Service::RemoveStrategy acquiring mutex id=" << id;
  std::lock_guard lock(mutex_);
  LOG_DEBUG() << "[LOCK] Service::RemoveStrategy mutex acquired id=" << id;
  for (auto& [symbol, ids] : strategy_groups_) {
    auto it = std::find(ids.begin(), ids.end(), id);
    if (it != ids.end()) {
      ids.erase(it);
      LOG_DEBUG() << "Strategy removed from cache strategy=" << id << " symbol=" << symbol;
      if (ids.empty()) {
        strategy_groups_.erase(symbol);
      }
      LOG_DEBUG() << "[LOCK] Service::RemoveStrategy releasing mutex id=" << id;
      return;
    }
  }
  LOG_DEBUG() << "[LOCK] Service::RemoveStrategy releasing mutex (not found) id=" << id;
}

void Service::Notify(std::int64_t uid, const Json& before, const Json& state,
                     const std::string& reason, bool opening) {
  std::string body;
  if (!state.at("last_price").is_null()) {
    body += "Current price: " + FormatYuan(state.at("last_price")) + " CNY\n";
  }
  for (auto i = before.at("trades").size(); i < state.at("trades").size();
       ++i) {
    const auto& fill = state.at("trades").at(i);
    if (fill.value("kind", "") == "auction") {
      body += "Opening gap: market " + fill.at("side").get<std::string>() +
              " " + std::to_string(fill.at("quantity").get<int>()) +
              " shares (open " + FormatYuan(fill.at("price")) +
              " CNY, slot " + FormatYuan(fill.at("level")) +
              " CNY). Confirm actual fill.\n";
    } else if (fill.value("kind", "") == "market") {
      body += "Market replenishment: buy " +
              std::to_string(fill.at("quantity").get<int>()) +
              " shares (reference " + FormatYuan(fill.at("price")) +
              " CNY). Confirm actual fill.\n";
    }
  }
  if (!opening) {
    std::vector<const Json*> previous_orders;
    for (const auto& old : before.at("orders")) {
      const auto& orders = state.at("orders");
      if (std::find(orders.begin(), orders.end(), old) == orders.end()) {
        previous_orders.push_back(&old);
      }
    }
    std::stable_sort(previous_orders.begin(), previous_orders.end(),
                     [](const Json* left, const Json* right) {
                       return left->at("price").get<int>() >
                              right->at("price").get<int>();
                     });
    for (const auto* order : previous_orders) {
      body += "Review previous order: " + FormatOrder(*order) + "\n";
    }
  }

  const auto& orders = state.at("orders");
  if (opening) {
    body += "Current recommendations:\n";
    for (const auto* order : SortOrders(orders)) {
      body += FormatOrder(*order) + "\n";
    }
  } else {
    body += "Current recommendations:\n";
    for (const auto* order : SortOrders(orders)) {
      body += FormatOrder(*order) + "\n";
    }
  }
  if (orders.empty() && opening) {
    body += "No open orders";
  }

  LOG_INFO() << "[BARK] Notification prepared uid=" << uid << " reason=\"" << reason << "\" body_length=" << body.size();
  LOG_DEBUG() << "[BARK] Notification body: " << body;
  QueueNotification(uid, state, reason, body);
}

bool Service::QueueNotification(std::int64_t uid, const Json& state,
                                const std::string& reason,
                                const std::string& body) {
  auto title =
      state.at("config").at("symbol").get<std::string>() + " · " + reason;
  db_manager_.QueueNotification(uid, title, body);
  return true;
}

void Service::NotifyNearby(std::int64_t uid, Json& state, int price) {
#ifdef GRIDWEAVER_ASHARE_MARKET_TEST
  auto seen = Json::object();
#else
  auto seen = state.value("nearby_alerts", Json::object());
#endif
  std::string body = "Current price: " + FormatYuan(price) + " CNY\n";
  std::vector<const Json*> nearby;
  std::vector<std::string> keys;
  for (const auto& order : state.at("orders")) {
    int target = order.at("price");
    auto side = order.at("side").get<std::string>();
    int gap = side == "buy" ? price - target : target - price;
    auto key = side + std::to_string(target);
    if (gap > 0 && 100LL * gap <= target && !seen.contains(key)) {
      nearby.push_back(&order);
      keys.push_back(std::move(key));
    }
  }
  std::stable_sort(nearby.begin(), nearby.end(), [](const Json* left,
                                                     const Json* right) {
    return left->at("price").get<int>() > right->at("price").get<int>();
  });
  for (const auto* order : nearby) {
    body += FormatOrder(*order) + "\n";
  }
  if (nearby.empty() ||
      !QueueNotification(uid, state, "Orders within 1%", body)) {
    return;
  }
#ifndef GRIDWEAVER_ASHARE_MARKET_TEST
  for (const auto& key : keys) {
    seen[key] = true;
  }
  state["nearby_alerts"] = std::move(seen);
#endif
}

void Service::Tick(
    const std::string& now,
    const std::function<market::Quote(std::string, std::string)>& fetch) {
  LOG_DEBUG() << "[TICK] Tick started now=" << now;
  const auto minute = now.substr(0, 12);
  const auto day = now.substr(0, 8);
  static bool first_tick = true;

  std::map<std::string, std::vector<std::int64_t>> groups;
#ifndef GRIDWEAVER_ASHARE_MARKET_TEST
  if (db_manager_.IsMarketClosed(day)) {
    LOG_DEBUG() << "[TICK] Market closed, returning";
    return;
  }
#endif
  LOG_DEBUG() << "[LOCK] Service::Tick acquiring Service mutex";
  {
    std::lock_guard lock(mutex_);
    LOG_DEBUG() << "[LOCK] Service::Tick Service mutex acquired";
    groups = strategy_groups_;
    LOG_DEBUG() << "[LOCK] Service::Tick releasing Service mutex";
  }
  LOG_DEBUG() << "[LOCK] Service::Tick Service mutex released";
  LOG_DEBUG() << "[TICK] Calling db_manager_.DeleteOldQuotes";
  db_manager_.DeleteOldQuotes(day);
  LOG_DEBUG() << "[TICK] DeleteOldQuotes returned";

  LOG_INFO() << "Tick started minute=" << minute << " symbols=" << groups.size()
             << " total_strategies=" << std::accumulate(groups.begin(), groups.end(), 0,
                                                        [](int sum, const auto& p) { return sum + p.second.size(); });

  market::VolumeMonitor::Volumes volumes;
  std::map<std::string, market::Quote> quotes;
  LOG_DEBUG() << "[TICK] Processing quotes for " << groups.size() << " symbols";
  for (const auto& [symbol, ids] : groups) {
    LOG_DEBUG() << "[TICK] Checking quote for symbol=" << symbol;
    if (db_manager_.QuoteExists(symbol, minute)) {
      LOG_DEBUG() << "Quote already processed symbol=" << symbol << " minute=" << minute
                  << " strategies=" << ids.size();
      continue;
    }
    LOG_DEBUG() << "Processing quote symbol=" << symbol << " minute=" << minute
                << " strategies=" << ids.size();

    LOG_DEBUG() << "[TICK] Fetching quote from market symbol=" << symbol;
    try {
      auto quote = fetch(symbol, now);
      LOG_DEBUG() << "[TICK] Quote fetched symbol=" << symbol << " price=" << quote.price;
      volumes.emplace(symbol, quote.volume);
      if (quote.rejection.empty()) {
        quotes.emplace(symbol, quote);
        LOG_INFO() << "Quote accepted symbol=" << symbol << " minute=" << minute
                   << " price_cents=" << quote.price << " volume=" << quote.volume;
      } else {
        LOG_WARNING() << "Quote rejected symbol=" << symbol << " minute=" << minute
                      << " volume=" << quote.volume << " reason=" << quote.rejection;
      }
    } catch (const std::exception& e) {
      LOG_WARNING() << "Quote fetch failed symbol=" << symbol << " minute=" << minute
                    << " error=" << e.what();
    }
  }
  LOG_DEBUG() << "[TICK] All quotes processed, checking market closure";
  LOG_DEBUG() << "[TICK] All quotes processed, checking market closure";

#ifndef GRIDWEAVER_ASHARE_MARKET_TEST
  if (volume_monitor_.IsClosed(now, volumes, groups.size())) {
    LOG_DEBUG() << "[TICK] Market detected as closed";
    db_manager_.InsertMarketClosure(day);
    LOG_NOTICE()
        << "Market closed: unchanged volume across all monitored stocks";
    return;
  }
#endif
  LOG_DEBUG() << "[TICK] Market open, processing strategies";
  struct PendingNotification {
    std::int64_t uid;
    Json before;
    Json state;
    std::string reason;
    bool opening;
    bool notify_nearby;
    int price;
  };
  std::vector<PendingNotification> pending_notifications;

  LOG_DEBUG() << "[TICK] Processing " << quotes.size() << " accepted quotes";
  for (const auto& [symbol, quote] : quotes) {
    LOG_DEBUG() << "[TICK] Processing strategies for symbol=" << symbol;
    int price = quote.open > 0 && now.substr(8, 4) < "0930" ? quote.open
                                                            : quote.price;
    for (auto id : groups.at(symbol)) {
      LOG_DEBUG() << "[TICK] Getting strategy data id=" << id;
      auto data = db_manager_.GetStrategyData(id);
      LOG_DEBUG() << "[TICK] Got strategy data id=" << id;
      if (data.id == 0) {
        continue;
      }

      auto uid = data.uid;
      auto state = data.doc;
      auto before = state;
      bool opening = data.day != day;
#ifndef GRIDWEAVER_ASHARE_MARKET_TEST
      if (!opening && now.substr(8, 4) < "0930") {
        continue;
      }
#endif

#ifdef GRIDWEAVER_ASHARE_MARKET_TEST
      const auto& config = state.at("config");
      market::RegisterTestConfig(
          config.at("symbol").get<std::string>(),
          config.at("lower").get<int>(),
          config.at("upper").get<int>(),
          config.at("step").get<int>());
#endif

      if (first_tick) {
        const auto& config = state.at("config");
        LOG_NOTICE() << "[STRATEGY_START] Strategy loaded strategy=" << id << " uid=" << uid
                     << " symbol=" << config.at("symbol").get<std::string>()
                     << " lower=" << config.at("lower").get<int>()
                     << " upper=" << config.at("upper").get<int>()
                     << " step=" << config.at("step").get<int>()
                     << " quantity=" << config.at("quantity").get<int>()
                     << " levels=" << config.at("levels").get<int>()
                     << " initial=" << config.at("initial").get<int>()
                     << " confirmed=" << before.at("confirmed").get<int>()
                     << " estimated=" << before.at("estimated").get<int>();
      }

      LOG_DEBUG() << "Strategy before quote strategy=" << id << " symbol=" << symbol
                  << " opening=" << opening << " confirmed=" << before.at("confirmed")
                  << " estimated=" << before.at("estimated") << " sellable=" << before.at("sellable")
                  << " orders=" << before.at("orders").size() << " trades=" << before.at("trades").size()
                  << " blocked=" << before.at("blocked").size();

      ash::ApplyQuote(state, price, now, opening ? quote.previous_close : 0,
                      opening ? quote.open : 0);
      bool filled = state.at("trades").size() > before.at("trades").size();

      LOG_INFO() << "Strategy after quote strategy=" << id << " symbol=" << state.at("config").at("symbol")
                 << " price_cents=" << price << " minute=" << minute << " opening=" << opening
                 << " filled=" << filled << " orders_changed=" << (before.at("orders") != state.at("orders"))
                 << " confirmed=" << state.at("confirmed") << " estimated=" << state.at("estimated")
                 << " sellable=" << state.at("sellable") << " orders=" << state.at("orders").size()
                 << " trades=" << state.at("trades").size() << " blocked=" << state.at("blocked").size();

      if (opening || filled) {
        pending_notifications.push_back({
            uid, before, state,
            opening && filled ? "Opening orders and simulated fills"
            : filled          ? "Simulated fill"
                              : "Opening orders",
            opening, false, price});
      }
      if (opening) {
        state.erase("nearby_alerts");
      } else {
        pending_notifications.push_back({uid, {}, state, "", false, true, price});
      }

      LOG_DEBUG() << "[TICK] Updating strategy state id=" << id;
      db_manager_.UpdateStrategyState(id, state, minute, day);
      LOG_DEBUG() << "[TICK] Strategy state updated id=" << id;
      if (filled) {
        LOG_NOTICE() << "Simulated fill strategy=" << id << " minute=" << minute;
      }
    }
  }

  LOG_DEBUG() << "[TICK] Processing " << pending_notifications.size() << " pending notifications";
  for (auto& notif : pending_notifications) {
    if (notif.notify_nearby) {
      NotifyNearby(notif.uid, notif.state, notif.price);
    } else {
      Notify(notif.uid, notif.before, notif.state, notif.reason, notif.opening);
    }
  }

  first_tick = false;
  LOG_DEBUG() << "[TICK] Tick completed";
}

bool Service::Deliver(
    const std::function<void(std::string, std::string, std::string)>& send) {
  DbManager::NotificationTask task;
  if (!db_manager_.GetPendingNotification(task)) {
    return false;
  }

  try {
    if (!task.key.empty()) {
      send(task.key, task.title, task.body);
    }
  } catch (const std::exception&) {
    const auto delay = 5LL << std::min<std::int64_t>(task.attempts, 9);
    db_manager_.RetryNotification(task.id, delay);
    LOG_WARNING() << "Bark delivery failed id=" << task.id << " attempt=" << task.attempts + 1
                  << " retry_seconds=" << delay;
    return true;
  }

  db_manager_.DeleteNotification(task.id);
  if (!task.key.empty()) {
    LOG_DEBUG() << "[BARK] Outbox item processed id=" << task.id;
  } else {
    LOG_DEBUG() << "[BARK] Notification skipped (no key) id=" << task.id;
  }
  return true;
}
