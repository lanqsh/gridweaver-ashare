#ifndef GRIDWEAVER_ASHARE_BACKEND_DB_MANAGER_H_
#define GRIDWEAVER_ASHARE_BACKEND_DB_MANAGER_H_

#include <functional>
#include <mutex>
#include <string>
#include <vector>

#include "db.h"
#include <nlohmann/json.hpp>

using Json = nlohmann::json;

class DbManager {
 public:
  explicit DbManager(const char* path);

  DbManager(const DbManager&) = delete;
  DbManager& operator=(const DbManager&) = delete;

  std::int64_t CreateStrategy(int uid, const Json& strategy);

  Json GetStrategy(std::int64_t id, int uid);

  std::vector<Json> ListStrategies(int uid);

  void UpdateStrategy(std::int64_t id, const Json& strategy);

  void DeleteStrategy(std::int64_t id, int uid);

  void InsertRequest(std::int64_t sid, const std::string& nonce,
                     const std::string& payload);

  std::string GetRequest(std::int64_t sid, const std::string& nonce);

  void DeleteRequests(std::int64_t sid);

  void InsertQuote(const std::string& symbol, const std::string& minute);

  bool QuoteExists(const std::string& symbol, const std::string& minute);

  void DeleteOldQuotes(const std::string& day);

  void InsertMarketClosure(const std::string& day);

  bool IsMarketClosed(const std::string& day);

  void UpdateStrategyState(std::int64_t id, const Json& state,
                           const std::string& minute, const std::string& day);

  void QueueNotification(std::int64_t uid, const std::string& title,
                         const std::string& body);

  struct NotificationTask {
    std::int64_t id;
    std::string key;
    std::string title;
    std::string body;
    std::int64_t attempts;
  };

  bool GetPendingNotification(NotificationTask& task);

  void DeleteNotification(std::int64_t id);

  void RetryNotification(std::int64_t id, std::int64_t delay);

  std::vector<std::int64_t> GetStrategyIdsBySymbol(const std::string& symbol);

  struct StrategyData {
    std::int64_t id;
    std::int64_t uid;
    Json doc;
    std::string day;
  };

  StrategyData GetStrategyData(std::int64_t id);

  void ExecuteInTransaction(const std::function<void()>& operation);

  Database& database() { return database_; }

 private:
  Database database_;
  std::mutex mutex_;
};

#endif
