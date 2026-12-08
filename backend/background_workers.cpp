#include "background_workers.h"

#include <chrono>

#include "logger.h"
#include "service.h"

BackgroundWorkers::BackgroundWorkers(Service& service,
                                     const std::string& bark_server)
    : service_(service),
      bark_server_(bark_server),
      polling_([this] { Poll(); }) {
  try {
    sending_ = std::thread([this] { Send(); });
  } catch (...) {
    running_ = false;
    polling_.join();
    throw;
  }
}

BackgroundWorkers::~BackgroundWorkers() {
  running_ = false;
  polling_.join();
  sending_.join();
}

void BackgroundWorkers::Poll() {
  std::string previous;
  while (running_) {
    try {
      auto timestamp = market::ShanghaiTimestamp();
      if (market::IsTradingMinute(timestamp) &&
          timestamp.substr(0, 12) != previous) {
        previous = timestamp.substr(0, 12);
        LOG_INFO() << "Polling quotes for minute=" << previous;
        service_.Tick(timestamp, market::FetchQuote);
      }
    } catch (const std::exception& e) {
      LOG_ERROR() << "scheduler: " << e.what();
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(250));
  }
}

void BackgroundWorkers::Send() {
  while (running_) {
    try {
      if (service_.Deliver(
              [this](std::string url, std::string title, std::string body) {
                market::PushNotification(url, title, body, bark_server_);
              })) {
        continue;
      }
    } catch (const std::exception& e) {
      LOG_ERROR() << "outbox: " << e.what();
    }
    std::this_thread::sleep_for(std::chrono::seconds(1));
  }
}
