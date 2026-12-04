#pragma once

#include <atomic>
#include <thread>

class Service;

class BackgroundWorkers {
 public:
  explicit BackgroundWorkers(Service& service);

  ~BackgroundWorkers();

 private:
  void Poll();

  void Send();

  Service& service_;
  std::atomic<bool> running_{true};
  std::thread polling_;
  std::thread sending_;
};
