#ifndef GRIDWEAVER_ASHARE_BACKEND_SERVICE_H_
#define GRIDWEAVER_ASHARE_BACKEND_SERVICE_H_

#include <functional>
#include <mutex>

#include "db.h"
#include "engine.h"
#include "market.h"

using Json = nlohmann::json;

class Service {
 public:
  explicit Service(const char* path);

  Database& database();

  std::mutex& mutex();

  void Save(std::int64_t id, const Json& state);

  void Notify(std::int64_t uid, const Json& before, const Json& state,
              const std::string& reason, bool opening = false);

  void Tick(
      const std::string& now,
      const std::function<market::Quote(std::string, std::string)>& fetch);

  bool Deliver(
      const std::function<void(std::string, std::string, std::string)>& send);

 private:
  bool QueueNotification(std::int64_t uid, const Json& state,
                         const std::string& reason, const std::string& body);
  void NotifyNearby(std::int64_t uid, Json& state, int price);
  market::VolumeMonitor volume_monitor_;
  Database database_;
  std::mutex mutex_;
};

#endif
