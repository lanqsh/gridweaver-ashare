#include "strategies.h"

#include <algorithm>

#include "logger.h"
#include "request_error.h"

Strategies::Strategies(Service& service)
    : service(service), db_manager(service.db_manager()) {}

Json Strategies::List(int uid) {
  auto list = db_manager.ListStrategies(uid);
  for (auto& strategy : list) {
    ash::UpgradeStrategy(strategy);
  }
  return list;
}

Json Strategies::Create(int uid, const Json& input) {
  LOG_INFO() << "Creating strategy uid=" << uid << " symbol=" << input.at("symbol")
             << " lower=" << input.at("lower") << " upper=" << input.at("upper")
             << " step=" << input.at("step") << " quantity=" << input.at("quantity")
             << " levels=" << input.at("levels") << " initial=" << input.at("initial");
  auto strategy = ash::CreateStrategy(input);
  LOG_DEBUG() << "[CALL] Strategies::Create calling db_manager.CreateStrategy";
  auto id = db_manager.CreateStrategy(uid, strategy);
  LOG_DEBUG() << "[CALL] Strategies::Create db_manager.CreateStrategy returned id=" << id;
  strategy["id"] = id;
  auto symbol = strategy.at("config").at("symbol").get<std::string>();
  LOG_DEBUG() << "[CALL] Strategies::Create calling service.AddStrategy id=" << id;
  service.AddStrategy(id, symbol);
  LOG_DEBUG() << "[CALL] Strategies::Create service.AddStrategy returned";
  LOG_NOTICE() << "Strategy created successfully id=" << id << " uid=" << uid
               << " symbol=" << symbol << " orders=" << strategy.at("orders").size();
  return strategy;
}

Json Strategies::Update(int uid, const std::string& sid, const Json& input) {
  LOG_INFO() << "Updating strategy id=" << sid << " uid=" << uid
             << " new_lower=" << input.at("lower") << " new_upper=" << input.at("upper")
             << " new_step=" << input.at("step") << " new_quantity=" << input.at("quantity")
             << " new_levels=" << input.at("levels");

  std::int64_t id = std::stoll(sid);
  auto strategy = db_manager.GetStrategy(id, uid);
  if (strategy.is_null()) {
    throw HttpError(404, "Strategy not found.");
  }

  strategy["id"] = id;
  auto before = strategy;
  LOG_DEBUG() << "Strategy before update id=" << id << " confirmed=" << before.at("confirmed")
              << " estimated=" << before.at("estimated") << " orders=" << before.at("orders").size();

  ash::UpdateConfig(strategy, input);
  strategy.erase("id");
  db_manager.UpdateStrategy(id, strategy);
  strategy["id"] = id;

  bool orders_changed = before.at("orders") != strategy.at("orders");
  if (orders_changed) {
    service.Notify(uid, before, strategy, "Grid parameters updated");
  }

  LOG_NOTICE() << "Strategy updated successfully id=" << id << " uid=" << uid
               << " orders=" << strategy.at("orders").size() << " version=" << strategy.at("version");
  return strategy;
}

void Strategies::Delete(int uid, const std::string& sid) {
  LOG_INFO() << "Deleting strategy id=" << sid << " uid=" << uid;
  std::int64_t id = std::stoll(sid);
  LOG_DEBUG() << "[CALL] Strategies::Delete calling db_manager.DeleteStrategy id=" << id;
  try {
    db_manager.DeleteStrategy(id, uid);
  } catch (const std::runtime_error&) {
    LOG_DEBUG() << "[CALL] Strategies::Delete db_manager.DeleteStrategy threw not found";
    throw HttpError(404, "Strategy not found.");
  }
  LOG_DEBUG() << "[CALL] Strategies::Delete db_manager.DeleteStrategy returned, calling service.RemoveStrategy";
  service.RemoveStrategy(id);
  LOG_DEBUG() << "[CALL] Strategies::Delete service.RemoveStrategy returned";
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

  std::int64_t id = std::stoll(sid);
  auto strategy = db_manager.GetStrategy(id, uid);
  if (strategy.is_null()) {
    throw HttpError(404, "Strategy not found.");
  }
  strategy["id"] = id;
  ash::UpgradeStrategy(strategy);

  auto previous_payload = db_manager.GetRequest(id, nonce);
  bool replay = !previous_payload.empty();
  bool should_notify = false;
  Json before;

  if (replay) {
    if (previous_payload != input.dump()) {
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

    db_manager.InsertRequest(id, nonce, input.dump());

    before = strategy;
    LOG_DEBUG() << "Strategy before trade strategy=" << id << " confirmed=" << before.at("confirmed")
                << " estimated=" << before.at("estimated") << " trades=" << before.at("trades").size();
    if (!input.contains("time") && !input.contains("id")) {
      input["time"] = market::ShanghaiTimestamp();
    }
    ash::CorrectTrade(strategy, input);
    strategy.erase("id");
    db_manager.UpdateStrategy(id, strategy);
    strategy["id"] = id;

    LOG_INFO() << "Strategy after trade strategy=" << id << " confirmed=" << strategy.at("confirmed")
               << " estimated=" << strategy.at("estimated") << " trades=" << strategy.at("trades").size()
               << " orders=" << strategy.at("orders").size();
    if (!input.contains("id") || before.at("orders") != strategy.at("orders") ||
        before.at("estimated") != strategy.at("estimated")) {
      should_notify = true;
    }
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
  return strategy;
}
