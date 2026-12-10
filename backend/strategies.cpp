#include "strategies.h"

#include <algorithm>

#include "logger.h"
#include "request_error.h"

Strategies::Strategies(Service& service)
    : service(service), db(service.database()) {}

Json Strategies::List(int uid) {
  Json list = Json::array();
  Query row(db, "SELECT id,doc FROM strategies WHERE uid=? ORDER BY id");
  row.Bind(1, uid);
  while (row.Next()) {
    auto strategy = Json::parse(row.Text(1));
    ash::UpgradeStrategy(strategy);
    strategy["id"] = row.Number(0);
    list.push_back(std::move(strategy));
  }
  return list;
}

Json Strategies::Create(int uid, const Json& input) {
  LOG_INFO() << "Creating strategy uid=" << uid << " symbol=" << input.at("symbol")
             << " lower=" << input.at("lower") << " upper=" << input.at("upper")
             << " step=" << input.at("step") << " quantity=" << input.at("quantity")
             << " levels=" << input.at("levels") << " initial=" << input.at("initial");
  auto strategy = ash::CreateStrategy(input);
  Query(db, "INSERT INTO strategies(uid,doc) VALUES(?,?)")
      .Bind(1, uid)
      .Bind(2, strategy.dump())
      .Next();
  strategy["id"] = sqlite3_last_insert_rowid(db.handle());
  auto id = strategy.at("id").get<std::int64_t>();
  auto symbol = strategy.at("config").at("symbol").get<std::string>();
  service.AddStrategy(id, symbol);
  LOG_NOTICE() << "Strategy created successfully id=" << id << " uid=" << uid
               << " symbol=" << symbol << " orders=" << strategy.at("orders").size();
  return strategy;
}

Json Strategies::Update(int uid, const std::string& sid, const Json& input) {
  LOG_INFO() << "Updating strategy id=" << sid << " uid=" << uid
             << " new_lower=" << input.at("lower") << " new_upper=" << input.at("upper")
             << " new_step=" << input.at("step") << " new_quantity=" << input.at("quantity")
             << " new_levels=" << input.at("levels");
  std::int64_t id;
  Json strategy;
  Json before;
  bool orders_changed;
  {
    Transaction tx(db);
    Query row(db, "SELECT id,doc FROM strategies WHERE id=? AND uid=?");
    row.Bind(1, sid).Bind(2, uid);
    if (!row.Next()) {
      throw HttpError(404, "Strategy not found.");
    }
    id = row.Number(0);
    strategy = Json::parse(row.Text(1));
    before = strategy;
    LOG_DEBUG() << "Strategy before update id=" << id << " confirmed=" << before.at("confirmed")
                << " estimated=" << before.at("estimated") << " orders=" << before.at("orders").size();
    ash::UpdateConfig(strategy, input);
    Query(db, "UPDATE strategies SET doc=? WHERE id=?")
        .Bind(1, strategy.dump())
        .Bind(2, id)
        .Next();
    orders_changed = before.at("orders") != strategy.at("orders");
    tx.Commit();
  }
  if (orders_changed) {
    service.Notify(uid, before, strategy, "Grid parameters updated");
  }
  LOG_NOTICE() << "Strategy updated successfully id=" << id << " uid=" << uid
               << " orders=" << strategy.at("orders").size() << " version=" << strategy.at("version");
  strategy["id"] = id;
  return strategy;
}

void Strategies::Delete(int uid, const std::string& sid) {
  LOG_INFO() << "Deleting strategy id=" << sid << " uid=" << uid;
  std::int64_t id;
  {
    Transaction tx(db);
    Query row(db, "SELECT id FROM strategies WHERE id=? AND uid=?");
    row.Bind(1, sid).Bind(2, uid);
    if (!row.Next()) {
      throw HttpError(404, "Strategy not found.");
    }
    id = row.Number(0);
    Query(db, "DELETE FROM strategies WHERE id=?").Bind(1, id).Next();
    Query(db, "DELETE FROM requests WHERE sid=?").Bind(1, id).Next();
    tx.Commit();
  }
  service.RemoveStrategy(id);
  LOG_NOTICE() << "Strategy deleted successfully id=" << id << " uid=" << uid;
}

Json Strategies::RecordTrade(int uid, const std::string& sid, Json input) {
  auto nonce = input.at("request_id").get<std::string>();
  if (nonce.empty() || nonce.size() > 128) {
    throw HttpError(400, "A valid request ID is required.");
  }
  LOG_INFO() << "Recording trade strategy=" << sid << " uid=" << uid
             << " side=" << input.at("side") << " status=" << input.at("status")
             << " price=" << input.at("price") << " quantity=" << input.at("quantity")
             << " level=" << input.at("level") << " request_id=" << nonce;
  std::int64_t id;
  Json strategy;
  Json before;
  bool replay;
  bool should_notify = false;
  {
    Transaction tx(db);
    Query row(db, "SELECT id,doc FROM strategies WHERE id=? AND uid=?");
    row.Bind(1, sid).Bind(2, uid);
    if (!row.Next()) {
      throw HttpError(404, "Strategy not found.");
    }
    id = row.Number(0);
    strategy = Json::parse(row.Text(1));
    ash::UpgradeStrategy(strategy);

    Query previous_request(
        db, "SELECT payload FROM requests WHERE sid=? AND nonce=?");
    previous_request.Bind(1, id).Bind(2, nonce);
    replay = previous_request.Next();
    if (replay) {
      if (previous_request.Text(0) != input.dump()) {
        throw HttpError(409, "Request ID already used for a different trade.");
      }
      LOG_WARNING() << "Trade request replay detected strategy=" << id << " request_id=" << nonce;
    } else {
      if (input.contains("expected_status")) {
        const auto& trades = strategy.at("trades");
        auto pending = std::find_if(
            trades.begin(), trades.end(),
            [&](const Json& trade) { return trade.at("id") == input.at("id"); });
        if (input.at("expected_status") != "simulated" ||
            pending == trades.end() || pending->at("status") != "simulated") {
          throw HttpError(409, "This fill is no longer awaiting confirmation.");
        }
        LOG_DEBUG() << "Confirming simulated trade id=" << input.at("id") << " strategy=" << id;
      }
      Query(db, "INSERT INTO requests VALUES(?,?,?)")
          .Bind(1, id)
          .Bind(2, nonce)
          .Bind(3, input.dump())
          .Next();

      before = strategy;
      LOG_DEBUG() << "Strategy before trade strategy=" << id << " confirmed=" << before.at("confirmed")
                  << " estimated=" << before.at("estimated") << " trades=" << before.at("trades").size();
      if (!input.contains("time") && !input.contains("id")) {
        input["time"] = market::ShanghaiTimestamp();
      }
      ash::CorrectTrade(strategy, input);
      Query(db, "UPDATE strategies SET doc=? WHERE id=?")
          .Bind(1, strategy.dump())
          .Bind(2, id)
          .Next();
      LOG_INFO() << "Strategy after trade strategy=" << id << " confirmed=" << strategy.at("confirmed")
                 << " estimated=" << strategy.at("estimated") << " trades=" << strategy.at("trades").size()
                 << " orders=" << strategy.at("orders").size();
      if (!input.contains("id") || before.at("orders") != strategy.at("orders") ||
          before.at("estimated") != strategy.at("estimated")) {
        should_notify = true;
      }
    }
    tx.Commit();
  }
  if (should_notify) {
    service.Notify(uid, before, strategy, "Trade record updated");
  }
  if (replay) {
    LOG_DEBUG() << "Trade request replayed strategy=" << id << " uid=" << uid << " request_id=" << nonce;
  } else {
    LOG_NOTICE() << "Trade recorded successfully strategy=" << id << " uid=" << uid
                 << " side=" << input.at("side") << " status=" << input.at("status");
  }
  strategy["id"] = id;
  return strategy;
}
