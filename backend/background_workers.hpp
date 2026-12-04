#pragma once

#include <atomic>
#include <chrono>
#include <thread>

#include "service.hpp"

class BackgroundWorkers {
 public:
  explicit BackgroundWorkers(Service& service) : service_(service), polling_([this] { Poll(); }) {
    try {
      sending_ = std::thread([this] { Send(); });
    } catch (...) {
      running_ = false;
      polling_.join();
      throw;
    }
  }

  ~BackgroundWorkers() {
    running_ = false;
    polling_.join();
    sending_.join();
  }

 private:
  void Poll() {
    std::string previous;
    while (running_) {
      try {
        auto timestamp = market::ShanghaiTimestamp();
        if (market::IsTradingMinute(timestamp) &&
            timestamp.substr(0, 12) != previous) {
          previous = timestamp.substr(0, 12);
          LOG_DEBUG() << "Polling quotes for " << previous;
          service_.Tick(timestamp, market::FetchQuote);
        }
      } catch (const std::exception& e) {
        LOG_ERROR() << "scheduler: " << e.what();
      }
      std::this_thread::sleep_for(std::chrono::milliseconds(250));
    }
  }

  void Send() {
    while (running_) {
      try {
        if (service_.Deliver(market::PushNotification)) {
          continue;
        }
      } catch (const std::exception& e) {
        LOG_ERROR() << "outbox: " << e.what();
      }
      std::this_thread::sleep_for(std::chrono::seconds(1));
    }
  }

  Service& service_;
  std::atomic<bool> running_{true};
  std::thread polling_;
  std::thread sending_;
};
