#ifndef GRIDWEAVER_ASHARE_BACKEND_MARKET_H_
#define GRIDWEAVER_ASHARE_BACKEND_MARKET_H_

// #define GRIDWEAVER_ASHARE_MARKET_TEST

#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <string_view>

namespace market {
namespace detail {
using View = std::string_view;

bool IsDecimal(View text);

void ValidateReply(View raw);
}  // namespace detail

std::string ShanghaiTimestamp();

bool IsTradingMinute(std::string stamp);

struct Quote {
  int price;
  std::uint64_t volume;
  std::string rejection;
  int previous_close = 0;
  int open = 0;
};

class VolumeMonitor {
 public:
  using Volumes = std::map<std::string, std::uint64_t>;

  bool IsClosed(const std::string& now, const Volumes& volumes,
                std::size_t monitored);

 private:
  Volumes previous_;
  std::string day_;
  int minute_ = -1;
  int equal_checks_ = 0;
};

Quote ParseObservation(std::string_view raw, std::string_view symbol,
                       std::string_view now);

int ParseQuote(std::string_view raw, std::string_view symbol,
               std::string_view now);

Quote FetchQuote(std::string symbol, std::string now);

std::string BarkDeviceKey(const std::string& destination,
                          const std::string& origin);
void PushNotification(std::string destination, std::string title,
                      std::string body, const std::string& origin);

#ifdef GRIDWEAVER_ASHARE_MARKET_TEST
void RegisterTestConfig(std::string_view symbol, int lower, int upper, int step);
#endif

}  // namespace market

#endif
