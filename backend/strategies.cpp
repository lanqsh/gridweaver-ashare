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
  auto strategy = ash::CreateStrategy(input);
  Query(db, "INSERT INTO strategies(uid,doc) VALUES(?,?)")
      .Bind(1, uid)
      .Bind(2, strategy.dump())
      .Next();
  strategy["id"] = sqlite3_last_insert_rowid(db.handle());
  LOG_NOTICE() << "Strategy created id=" << strategy.at("id") << " uid=" << uid;
  return strategy;
}

Json Strategies::Update(int uid, const std::string& sid, const Json& input) {
  Transaction tx(db);
  Query row(db, "SELECT id,doc FROM strategies WHERE id=? AND uid=?");
  row.Bind(1, sid).Bind(2, uid);
  if (!row.Next()) {
    throw HttpError(404, "Strategy not found.");
  }
  auto id = row.Number(0);
  auto strategy = Json::parse(row.Text(1));
  auto before = strategy;
  ash::UpdateConfig(strategy, input);
  service.Save(id, strategy);
  if (before.at("orders") != strategy.at("orders")) {
    service.Notify(uid, before, strategy, "Grid parameters updated");
  }
  tx.Commit();
  LOG_NOTICE() << "Strategy configuration updated id=" << id << " uid=" << uid;
  strategy["id"] = id;
  return strategy;
}

Json Strategies::RecordTrade(int uid, const std::string& sid, Json input) {
  auto nonce = input.at("request_id").get<std::string>();
  if (nonce.empty() || nonce.size() > 128) {
    throw HttpError(400, "A valid request ID is required.");
  }
  Transaction tx(db);
  Query row(db, "SELECT id,doc FROM strategies WHERE id=? AND uid=?");
  row.Bind(1, sid).Bind(2, uid);
  if (!row.Next()) {
    throw HttpError(404, "Strategy not found.");
  }
  auto id = row.Number(0);
  auto strategy = Json::parse(row.Text(1));
  ash::UpgradeStrategy(strategy);

  Query previous_request(
      db, "SELECT payload FROM requests WHERE sid=? AND nonce=?");
  previous_request.Bind(1, id).Bind(2, nonce);
  const bool replay = previous_request.Next();
  if (replay) {
    if (previous_request.Text(0) != input.dump()) {
      throw HttpError(409, "Request ID already used for a different trade.");
    }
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
    }
    Query(db, "INSERT INTO requests VALUES(?,?,?)")
        .Bind(1, id)
        .Bind(2, nonce)
        .Bind(3, input.dump())
        .Next();

    auto before = strategy;
    if (!input.contains("time") && !input.contains("id")) {
      input["time"] = market::ShanghaiTimestamp();
    }
    ash::CorrectTrade(strategy, input);
    service.Save(id, strategy);
    if (!input.contains("id") || before.at("orders") != strategy.at("orders") ||
        before.at("estimated") != strategy.at("estimated")) {
      service.Notify(uid, before, strategy, "Trade record updated");
    }
  }
  tx.Commit();
  if (replay) {
    LOG_DEBUG() << "Trade request replayed strategy=" << id << " uid=" << uid;
  } else {
    LOG_NOTICE() << "Trade record updated strategy=" << id << " uid=" << uid;
  }
  strategy["id"] = id;
  return strategy;
}
