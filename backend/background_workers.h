#pragma once

#include <atomic>
#include <string>
#include <thread>

class Service;

class BackgroundWorkers {
 public:
  BackgroundWorkers(Service& service, const std::string& bark_server);

  ~BackgroundWorkers();

 private:
  void Poll();

  void Send();

  Service& service_;
  std::string bark_server_;
  std::atomic<bool> running_{true};
  std::thread polling_;
  std::thread sending_;
};
