#include "service.h"

#include <algorithm>
#include <iomanip>
#include <map>
#include <sstream>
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

Service::Service(const char* path) : database_(path) {}

Database& Service::database() { return database_; }

std::mutex& Service::mutex() { return mutex_; }

void Service::Save(std::int64_t id, const Json& state) {
  Query(database_, "UPDATE strategies SET doc=? WHERE id=?")
      .Bind(1, state.dump())
      .Bind(2, id)
      .Next();
}

void Service::Notify(std::int64_t uid, const Json& before, const Json& state,
                     const std::string& reason, bool opening) {
  std::string body;
  for (auto i = before.at("trades").size(); i < state.at("trades").size();
       ++i) {
    const auto& fill = state.at("trades").at(i);
    if (fill.value("kind", "") == "market") {
      body += "Market replenishment: buy " +
              std::to_string(fill.at("quantity").get<int>()) +
              " shares (reference " + FormatYuan(fill.at("price")) +
              " CNY). Confirm actual fill.\n";
    }
  }
  if (!opening) {
    for (const auto& old : before.at("orders")) {
      const auto& orders = state.at("orders");
      if (std::find(orders.begin(), orders.end(), old) == orders.end()) {
        body += "Review previous order: " + FormatOrder(old) + "\n";
      }
    }
  }

  const auto reference = opening ? state.at("last_price").get<int>() : 0;
  body += opening
              ? "Orders within +/-10% of " + FormatYuan(reference) + " CNY:\n"
              : "Current recommendations:\n";
  bool listed = false;
  for (const auto& order : state.at("orders")) {
    const auto price = order.at("price").get<int>();
    if (opening &&
        (10LL * price < 9LL * reference || 10LL * price > 11LL * reference))
      continue;
    body += FormatOrder(order) + "\n";
    listed = true;
  }
  if (!listed) {
    body += opening ? "No orders in this range" : "No open orders";
  }

  auto title =
      state.at("config").at("symbol").get<std::string>() + " · " + reason;
  Query(database_,
        "INSERT INTO outbox(uid,title,body) SELECT id,?,? FROM users WHERE "
        "id=? AND bark<>''")
      .Bind(1, title)
      .Bind(2, body)
      .Bind(3, uid)
      .Next();
}

void Service::Tick(
    const std::string& now,
    const std::function<market::Quote(std::string, std::string)>& fetch) {
  const auto minute = now.substr(0, 12);
  const auto day = now.substr(0, 8);
  std::map<std::string, std::vector<std::int64_t>> groups;
  {
    std::lock_guard lock(mutex_);
    if (Query(database_, "SELECT 1 FROM market_closures WHERE day=?")
            .Bind(1, day)
            .Next()) {
      return;
    }
    Query rows(database_, "SELECT id,doc FROM strategies WHERE minute<>?");
    rows.Bind(1, minute);
    while (rows.Next()) {
      groups[Json::parse(rows.Text(1))
                 .at("config")
                 .at("symbol")
                 .get<std::string>()]
          .push_back(rows.Number(0));
    }
    Query(database_, "DELETE FROM quotes WHERE minute<?").Bind(1, day).Next();
  }

  market::VolumeMonitor::Volumes volumes;
  std::map<std::string, int> prices;
  for (const auto& [symbol, ids] : groups) {
    {
      std::lock_guard lock(mutex_);
      Query(database_, "INSERT OR IGNORE INTO quotes VALUES(?,?)")
          .Bind(1, symbol)
          .Bind(2, minute)
          .Next();
      if (!sqlite3_changes(database_.handle())) {
        continue;
      }
    }

    try {
      auto quote = fetch(symbol, now);
      volumes.emplace(symbol, quote.volume);
      if (quote.rejection.empty()) {
        prices.emplace(symbol, quote.price);
      } else {
        LOG_WARNING() << symbol << " quote: " << quote.rejection;
      }
    } catch (const std::exception& e) {
      LOG_WARNING() << symbol << " quote: " << e.what();
    }
  }

  if (volume_monitor_.IsClosed(now, volumes, groups.size())) {
    std::lock_guard lock(mutex_);
    Query(database_, "INSERT OR IGNORE INTO market_closures(day) VALUES(?)")
        .Bind(1, day)
        .Next();
    LOG_DEBUG()
        << "Market closed: unchanged volume across all monitored stocks";
    return;
  }
  for (const auto& [symbol, price] : prices) {
    for (auto id : groups.at(symbol)) {
      std::lock_guard lock(mutex_);
      Transaction tx(database_);
      Query row(database_, "SELECT uid,doc,day FROM strategies WHERE id=?");
      row.Bind(1, id);
      if (!row.Next()) {
        continue;
      }

      auto uid = row.Number(0);
      auto state = Json::parse(row.Text(1));
      auto before = state;
      bool opening = row.Text(2) != day;
      ash::ApplyQuote(state, price, now);
      bool filled = state.at("trades").size() > before.at("trades").size();
      if (opening || filled || before.at("orders") != state.at("orders")) {
        Notify(uid, before, state,
               opening && filled ? "Opening orders and simulated fills"
               : filled          ? "Simulated fill"
               : opening         ? "Opening orders"
                                 : "Updated orders",
               opening);
      }

      Query(database_, "UPDATE strategies SET doc=?,minute=?,day=? WHERE id=?")
          .Bind(1, state.dump())
          .Bind(2, minute)
          .Bind(3, day)
          .Bind(4, id)
          .Next();
      tx.Commit();
    }
  }
}

bool Service::Deliver(
    const std::function<void(std::string, std::string, std::string)>& send) {
  std::int64_t id;
  std::int64_t attempts;
  std::string key;
  std::string title;
  std::string body;
  {
    std::lock_guard lock(mutex_);
    Query row(database_,
              "SELECT o.id,u.bark,o.title,o.body,o.attempts FROM outbox o "
              "JOIN users u ON u.id=o.uid WHERE o.due<=unixepoch() AND NOT "
              "EXISTS (SELECT 1 FROM outbox p WHERE p.uid=o.uid AND "
              "p.id<o.id) ORDER BY o.id LIMIT 1");
    if (!row.Next()) {
      return false;
    }
    id = row.Number(0);
    key = row.Text(1);
    title = row.Text(2);
    body = row.Text(3);
    attempts = row.Number(4);
  }

  try {
    if (!key.empty()) {
      send(key, title, body);
    }
  } catch (const std::exception&) {
    LOG_WARNING() << "Bark delivery " << id << " failed; queued for retry";
    std::lock_guard lock(mutex_);
    Query(database_,
          "UPDATE outbox SET attempts=attempts+1,due=unixepoch()+? WHERE id=?")
        .Bind(1, 5LL << std::min<std::int64_t>(attempts, 9))
        .Bind(2, id)
        .Next();
    return true;
  }

  std::lock_guard lock(mutex_);
  Query(database_, "DELETE FROM outbox WHERE id=?").Bind(1, id).Next();
  return true;
}
