#include "db_manager.h"

#include "logger.h"

DbManager::DbManager(const char* path) : database_(path) {}

std::int64_t DbManager::CreateStrategy(int uid, const Json& strategy) {
  LOG_DEBUG() << "[LOCK] DbManager::CreateStrategy acquiring mutex uid=" << uid;
  std::lock_guard lock(mutex_);
  LOG_DEBUG() << "[LOCK] DbManager::CreateStrategy mutex acquired uid=" << uid;
  Query(database_, "INSERT INTO strategies(uid,doc) VALUES(?,?)")
      .Bind(1, uid)
      .Bind(2, strategy.dump())
      .Next();
  auto id = sqlite3_last_insert_rowid(database_.handle());
  LOG_DEBUG() << "[LOCK] DbManager::CreateStrategy releasing mutex id=" << id;
  return id;
}

Json DbManager::GetStrategy(std::int64_t id, int uid) {
  std::lock_guard lock(mutex_);
  Query row(database_, "SELECT doc FROM strategies WHERE id=? AND uid=?");
  row.Bind(1, id).Bind(2, uid);
  if (!row.Next()) {
    return Json();
  }
  return Json::parse(row.Text(0));
}

std::vector<Json> DbManager::ListStrategies(int uid) {
  std::lock_guard lock(mutex_);
  std::vector<Json> list;
  Query row(database_, uid < 0 ? "SELECT id,doc FROM strategies ORDER BY id"
                               : "SELECT id,doc FROM strategies WHERE uid=? ORDER BY id");
  if (uid >= 0) {
    row.Bind(1, uid);
  }
  while (row.Next()) {
    auto strategy = Json::parse(row.Text(1));
    strategy["id"] = row.Number(0);
    list.push_back(std::move(strategy));
  }
  return list;
}

void DbManager::UpdateStrategy(std::int64_t id, const Json& strategy) {
  LOG_DEBUG() << "[LOCK] DbManager::UpdateStrategy acquiring mutex id=" << id;
  std::lock_guard lock(mutex_);
  LOG_DEBUG() << "[LOCK] DbManager::UpdateStrategy mutex acquired id=" << id;
  Query(database_, "UPDATE strategies SET doc=? WHERE id=?")
      .Bind(1, strategy.dump())
      .Bind(2, id)
      .Next();
  LOG_DEBUG() << "[LOCK] DbManager::UpdateStrategy releasing mutex id=" << id;
}

void DbManager::DeleteStrategy(std::int64_t id, int uid) {
  LOG_DEBUG() << "[LOCK] DbManager::DeleteStrategy acquiring mutex id=" << id << " uid=" << uid;
  std::lock_guard lock(mutex_);
  LOG_DEBUG() << "[LOCK] DbManager::DeleteStrategy mutex acquired id=" << id;
  Transaction tx(database_);
  Query row(database_, "SELECT id FROM strategies WHERE id=? AND uid=?");
  row.Bind(1, id).Bind(2, uid);
  if (!row.Next()) {
    LOG_DEBUG() << "[LOCK] DbManager::DeleteStrategy releasing mutex (not found) id=" << id;
    throw std::runtime_error("Strategy not found");
  }
  Query(database_, "DELETE FROM strategies WHERE id=?").Bind(1, id).Next();
  Query(database_, "DELETE FROM requests WHERE sid=?").Bind(1, id).Next();
  tx.Commit();
  LOG_DEBUG() << "[LOCK] DbManager::DeleteStrategy releasing mutex id=" << id;
}

void DbManager::InsertRequest(std::int64_t sid, const std::string& nonce,
                              const std::string& payload) {
  std::lock_guard lock(mutex_);
  Query(database_, "INSERT INTO requests VALUES(?,?,?)")
      .Bind(1, sid)
      .Bind(2, nonce)
      .Bind(3, payload)
      .Next();
}

std::string DbManager::GetRequest(std::int64_t sid, const std::string& nonce) {
  std::lock_guard lock(mutex_);
  Query row(database_, "SELECT payload FROM requests WHERE sid=? AND nonce=?");
  row.Bind(1, sid).Bind(2, nonce);
  if (!row.Next()) {
    return "";
  }
  return row.Text(0);
}

void DbManager::DeleteRequests(std::int64_t sid) {
  std::lock_guard lock(mutex_);
  Query(database_, "DELETE FROM requests WHERE sid=?").Bind(1, sid).Next();
}

void DbManager::InsertQuote(const std::string& symbol,
                            const std::string& minute) {
  std::lock_guard lock(mutex_);
  Query(database_, "INSERT OR IGNORE INTO quotes VALUES(?,?)")
      .Bind(1, symbol)
      .Bind(2, minute)
      .Next();
}

bool DbManager::QuoteExists(const std::string& symbol,
                            const std::string& minute) {
  std::lock_guard lock(mutex_);
  Query(database_, "INSERT OR IGNORE INTO quotes VALUES(?,?)")
      .Bind(1, symbol)
      .Bind(2, minute)
      .Next();
  return sqlite3_changes(database_.handle()) == 0;
}

void DbManager::DeleteOldQuotes(const std::string& day) {
  std::lock_guard lock(mutex_);
  Query(database_, "DELETE FROM quotes WHERE minute<?").Bind(1, day).Next();
}

void DbManager::InsertMarketClosure(const std::string& day) {
  std::lock_guard lock(mutex_);
  Query(database_, "INSERT OR IGNORE INTO market_closures(day) VALUES(?)")
      .Bind(1, day)
      .Next();
}

bool DbManager::IsMarketClosed(const std::string& day) {
  std::lock_guard lock(mutex_);
  Query row(database_, "SELECT 1 FROM market_closures WHERE day=?");
  row.Bind(1, day);
  return row.Next();
}

void DbManager::UpdateStrategyState(std::int64_t id, const Json& state,
                                    const std::string& minute,
                                    const std::string& day) {
  std::lock_guard lock(mutex_);
  Query(database_, "UPDATE strategies SET doc=?,minute=?,day=? WHERE id=?")
      .Bind(1, state.dump())
      .Bind(2, minute)
      .Bind(3, day)
      .Bind(4, id)
      .Next();
}

void DbManager::QueueNotification(std::int64_t uid, const std::string& title,
                                  const std::string& body) {
  std::lock_guard lock(mutex_);
  Query(database_,
        "INSERT INTO outbox(uid,title,body) SELECT id,?,? FROM users WHERE "
        "id=? AND bark<>''")
      .Bind(1, title)
      .Bind(2, body)
      .Bind(3, uid)
      .Next();
}

bool DbManager::GetPendingNotification(NotificationTask& task) {
  std::lock_guard lock(mutex_);
  Query row(database_,
            "SELECT o.id,u.bark,o.title,o.body,o.attempts FROM outbox o "
            "JOIN users u ON u.id=o.uid WHERE o.due<=unixepoch() AND NOT "
            "EXISTS (SELECT 1 FROM outbox p WHERE p.uid=o.uid AND "
            "p.id<o.id) ORDER BY o.id LIMIT 1");
  if (!row.Next()) {
    return false;
  }
  task.id = row.Number(0);
  task.key = row.Text(1);
  task.title = row.Text(2);
  task.body = row.Text(3);
  task.attempts = row.Number(4);
  return true;
}

void DbManager::DeleteNotification(std::int64_t id) {
  std::lock_guard lock(mutex_);
  Query(database_, "DELETE FROM outbox WHERE id=?").Bind(1, id).Next();
}

void DbManager::RetryNotification(std::int64_t id, std::int64_t delay) {
  std::lock_guard lock(mutex_);
  Query(database_,
        "UPDATE outbox SET attempts=attempts+1,due=unixepoch()+? WHERE id=?")
      .Bind(1, delay)
      .Bind(2, id)
      .Next();
}

std::vector<std::int64_t> DbManager::GetStrategyIdsBySymbol(
    const std::string& symbol) {
  std::lock_guard lock(mutex_);
  std::vector<std::int64_t> ids;
  Query row(database_, "SELECT id FROM strategies");
  while (row.Next()) {
    ids.push_back(row.Number(0));
  }
  return ids;
}

DbManager::StrategyData DbManager::GetStrategyData(std::int64_t id) {
  std::lock_guard lock(mutex_);
  Query row(database_, "SELECT uid,doc,day FROM strategies WHERE id=?");
  row.Bind(1, id);
  if (!row.Next()) {
    return {};
  }
  StrategyData data;
  data.id = id;
  data.uid = row.Number(0);
  data.doc = Json::parse(row.Text(1));
  data.day = row.Text(2);
  return data;
}

void DbManager::ExecuteInTransaction(const std::function<void()>& operation) {
  std::lock_guard lock(mutex_);
  Transaction tx(database_);
  operation();
  tx.Commit();
}
