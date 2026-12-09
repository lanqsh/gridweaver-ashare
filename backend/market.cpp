#include "market.h"

#include <curl/curl.h>

#include <array>
#include <charconv>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <limits>
#include <memory>
#include <mutex>
#include <nlohmann/json.hpp>
#include <stdexcept>

#include "logger.h"

namespace market {

namespace detail {

bool IsDecimal(View text) {
  return !text.empty() && text.find_first_not_of("0123456789") == View::npos;
}

static int Number(View text) {
  int value = 0;
  for (char c : text) {
    value = value * 10 + (c - '0');
  }
  return value;
}

static int SessionSeconds(View text) {
  if (text.size() != 14 || !IsDecimal(text)) {
    return -1;
  }
  int year = Number(text.substr(0, 4));
  int month = Number(text.substr(4, 2));
  int day = Number(text.substr(6, 2));

  constexpr int kDaysPerMonth[] = {31, 28, 31, 30, 31, 30,
                                   31, 31, 30, 31, 30, 31};
  if (year < 1 || month < 1 || month > 12) {
    return -1;
  }
  bool leap = year % 4 == 0 && (year % 100 != 0 || year % 400 == 0);
  if (day < 1 || day > kDaysPerMonth[month - 1] + (month == 2 && leap)) {
    return -1;
  }

  int hour = Number(text.substr(8, 2));
  int minute_of_hour = Number(text.substr(10, 2));
  int second = Number(text.substr(12, 2));
  int minute = hour * 60 + minute_of_hour;
  if (hour > 23 || minute_of_hour > 59 || second > 59) {
    return -1;
  }
#ifndef GRIDWEAVER_ASHARE_MARKET_TEST
  constexpr int kWeekdayOffsets[] = {0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4};
  year -= month < 3;
  int weekday = (year + year / 4 - year / 100 + year / 400 +
                 kWeekdayOffsets[month - 1] + day) %
                7;
  if (weekday == 0 || weekday == 6 ||
      !((minute >= 565 && minute <= 690) || (minute >= 780 && minute <= 900))) {
    return -1;
  }
#endif
  return minute * 60 + second;
}

static bool IsValidSymbol(View text) {
  return text.size() == 8 &&
         (text.substr(0, 2) == "sh" || text.substr(0, 2) == "sz") &&
         IsDecimal(text.substr(2));
}

static int ParseCents(View text) {
  auto dot = text.find('.');
  auto whole = text.substr(0, dot);
  auto fraction = dot == View::npos ? View{} : text.substr(dot + 1);
  int yuan = 0;
  if (!IsDecimal(whole) ||
      (dot != View::npos && (!IsDecimal(fraction) || fraction.size() > 2)) ||
      std::from_chars(whole.data(), whole.data() + whole.size(), yuan).ec !=
          std::errc{}) {
    throw std::runtime_error("invalid quote price");
  }

  int fen = Number(fraction) * (fraction.size() == 1 ? 10 : 1);
  if (yuan > (std::numeric_limits<int>::max() - fen) / 100 ||
      (yuan == 0 && fen == 0)) {
    throw std::runtime_error("invalid quote price");
  }
  return yuan * 100 + fen;
}

}  // namespace detail

#ifdef GRIDWEAVER_ASHARE_MARKET_TEST

struct TestConfig {
  int lower;
  int upper;
  int step;
};

static std::mutex g_config_mutex;
static std::map<std::string, TestConfig> g_test_configs;

namespace detail {

static int TestPrice(View symbol, View now, int price) {
  constexpr int kDirections[] = {1, 1, 1, -1, -1};
  constexpr size_t kDirectionCount = sizeof(kDirections) / sizeof(kDirections[0]);

  struct State {
    int current_price;
    size_t index;
    bool initialized;
  };
  static std::mutex mutex;
  static std::map<std::string, State> states;
  std::lock_guard lock(mutex);

  TestConfig config;
  {
    std::lock_guard config_lock(g_config_mutex);
    auto it = g_test_configs.find(std::string(symbol));
    if (it == g_test_configs.end()) {
      config = {price, price, 50};
    } else {
      config = it->second;
    }
  }

  auto entry = states.try_emplace(std::string(symbol), State{(config.lower + config.upper) / 2, 0, false});
  auto& state = entry.first->second;

  if (!state.initialized) {
    state.initialized = true;
    return state.current_price;
  }

  state.current_price += kDirections[state.index] * config.step;
  state.index = (state.index + 1) % kDirectionCount;

  if (state.current_price <= 0 || state.current_price > std::numeric_limits<int>::max()) {
    throw std::runtime_error("test quote price out of range");
  }

  return state.current_price;
}

}  // namespace detail

#endif

namespace detail {

static size_t ReceiveBody(char* data, size_t size, size_t count,
                          void* target) noexcept {
  auto& out = *static_cast<std::string*>(target);
  constexpr size_t kMaxBodySize = 65536;
  if (size && count > (kMaxBodySize - out.size()) / size) {
    return 0;
  }
  try {
    out.append(data, size * count);
  } catch (...) {
    return 0;
  }
  return size * count;
}

static std::string RequestBody(const std::string& url,
                               const std::string* payload = nullptr) {
  std::string response;
  using Headers = std::unique_ptr<curl_slist, decltype(&curl_slist_free_all)>;
  Headers headers(nullptr, curl_slist_free_all);
  std::unique_ptr<CURL, decltype(&curl_easy_cleanup)> handle(curl_easy_init(),
                                                             curl_easy_cleanup);
  if (!handle) {
    throw std::runtime_error("HTTPS initialization failed");
  }

  auto set = [&](CURLoption option, auto value) {
    if (curl_easy_setopt(handle.get(), option, value) != CURLE_OK) {
      throw std::runtime_error("HTTPS configuration failed");
    }
  };
  set(CURLOPT_URL, url.c_str());
  set(CURLOPT_NOSIGNAL, 1L);
  set(CURLOPT_CONNECTTIMEOUT, 5L);
  set(CURLOPT_TIMEOUT, 12L);
  set(CURLOPT_WRITEFUNCTION, &ReceiveBody);
  set(CURLOPT_WRITEDATA, &response);
  if (payload) {
    headers.reset(curl_slist_append(nullptr, "Content-Type: application/json"));
    if (!headers) {
      throw std::runtime_error("HTTPS configuration failed");
    }
    set(CURLOPT_HTTPHEADER, headers.get());
    set(CURLOPT_POSTFIELDSIZE_LARGE, static_cast<curl_off_t>(payload->size()));
    set(CURLOPT_POSTFIELDS, payload->c_str());
  }

  long status = 0;
  if (curl_easy_perform(handle.get()) != CURLE_OK) {
    throw std::runtime_error("HTTPS transfer failed");
  }
  if (curl_easy_getinfo(handle.get(), CURLINFO_RESPONSE_CODE, &status) !=
          CURLE_OK ||
      status != 200) {
    throw std::runtime_error("unexpected HTTP status");
  }
  return response;
}

void ValidateReply(View raw) {
  auto reply = nlohmann::json::parse(raw.begin(), raw.end(), nullptr, false);
  auto code = reply.find("code");
  if (code == reply.end() || !code->is_number_integer() || *code != 200) {
    throw std::runtime_error("Bark rejected notification");
  }
}

}  // namespace detail

std::string ShanghaiTimestamp() {
  using std::chrono::system_clock;
  auto shifted =
      system_clock::to_time_t(system_clock::now() + std::chrono::hours(8));
  std::tm local{};
  if (gmtime_r(&shifted, &local) == nullptr) {
    throw std::runtime_error("clock conversion failed");
  }

  char out[15];
  if (std::strftime(out, sizeof(out), "%Y%m%d%H%M%S", &local) != 14) {
    throw std::runtime_error("clock format failed");
  }
  return out;
}

bool IsTradingMinute(std::string stamp) {
#ifdef GRIDWEAVER_ASHARE_MARKET_TEST
  return true;
#else
  return detail::SessionSeconds(stamp) >= 0;
#endif
}

bool VolumeMonitor::IsClosed(const std::string& now, const Volumes& volumes,
                             std::size_t monitored) {
  int seconds = detail::SessionSeconds(now);
  int minute = seconds / 60;
  auto day = now.substr(0, 8);
  if (day != day_ || minute != minute_ + 1) {
    equal_checks_ = 0;
  }
  day_ = day;
  minute_ = minute;
  if (volumes.empty() || volumes.size() != monitored || seconds < 0) {
    equal_checks_ = 0;
  } else if (equal_checks_ == 0 || volumes != previous_) {
    previous_ = volumes;
    equal_checks_ = 1;
  } else if (equal_checks_ < 10) {
    ++equal_checks_;
  }
  return equal_checks_ == 10;
}

Quote ParseObservation(std::string_view raw, std::string_view symbol,
                       std::string_view now) {
  using detail::View;
  if (!detail::IsValidSymbol(symbol)) {
    throw std::runtime_error("invalid quote symbol");
  }
  while (!raw.empty() && (raw.back() == '\n' || raw.back() == '\r')) {
    raw.remove_suffix(1);
  }
  const std::string prefix = "v_" + std::string(symbol) + "=\"";
  if (raw.substr(0, prefix.size()) != prefix ||
      raw.size() < prefix.size() + 2 || raw.substr(raw.size() - 2) != "\";") {
    throw std::runtime_error("unexpected Tencent record");
  }
  raw.remove_prefix(prefix.size());
  raw.remove_suffix(2);

  std::array<View, 41> fields{};
  size_t start = 0;
  size_t index = 0;
  for (size_t i = 0; i <= raw.size(); ++i) {
    if (i == raw.size() || raw[i] == '~') {
      if (index < fields.size()) {
        fields[index] = raw.substr(start, i - start);
      }
      ++index;
      start = i + 1;
      continue;
    }
    unsigned char c = raw[i];
    if (c >= 0x81 && c <= 0xfe && i + 1 < raw.size()) {
      unsigned char trail = raw[++i];
      if (trail >= 0x40 && trail <= 0xfe && trail != 0x7f) {
        continue;
      }
      throw std::runtime_error("invalid quote encoding");
    }
    if (c < 0x20 || c > 0x7e || c == '"') {
      throw std::runtime_error("invalid quote encoding");
    }
  }

  if (index < fields.size() ||
      fields[0] != (symbol.substr(0, 2) == "sh" ? "1" : "51") ||
      fields[1].empty() || fields[2] != symbol.substr(2)) {
    throw std::runtime_error("invalid quote identity");
  }

  int current = detail::SessionSeconds(now);
  int quoted = detail::SessionSeconds(fields[30]);
  std::uint64_t volume = 0;
  if (!detail::IsDecimal(fields[6]) ||
      std::from_chars(fields[6].data(), fields[6].data() + fields[6].size(),
                      volume)
              .ec != std::errc{}) {
    throw std::runtime_error("invalid quote volume");
  }
  if (current < 0 || quoted < 0 || fields[30] > now) {
    throw std::runtime_error("stale or invalid quote time");
  }
#ifdef GRIDWEAVER_ASHARE_MARKET_TEST
  return {detail::TestPrice(symbol, now, detail::ParseCents(fields[3])),
          volume, {}};
#else
  if (now.substr(0, 8) != fields[30].substr(0, 8) || current - quoted > 60) {
    return {0, volume, "stale or invalid quote time"};
  }
  if (volume == 0 || !fields[40].empty()) {
    return {0, volume, "inactive or suspended quote"};
  }
  const int last_price = detail::ParseCents(fields[3]);
  const int previous_close = detail::ParseCents(fields[4]);
  const int open = detail::ParseCents(fields[5]);
  return {last_price, volume, {}, previous_close, open};
#endif
}

int ParseQuote(std::string_view raw, std::string_view symbol,
               std::string_view now) {
  auto quote = ParseObservation(raw, symbol, now);
  if (!quote.rejection.empty()) {
    throw std::runtime_error(quote.rejection);
  }
  return quote.price;
}

Quote FetchQuote(std::string symbol, std::string now) {
  if (!detail::IsValidSymbol(symbol) || !IsTradingMinute(now)) {
    throw std::runtime_error("invalid quote request");
  }

  LOG_DEBUG() << "Fetching quote symbol=" << symbol << " minute=" << now.substr(0, 12);
  auto raw = detail::RequestBody("https://qt.gtimg.cn/q=" + symbol);
  auto received = ShanghaiTimestamp();
  if (now.substr(0, 12) != received.substr(0, 12)) {
    LOG_WARNING() << "Quote arrived late symbol=" << symbol << " scheduled=" << now.substr(0, 12) << " received=" << received.substr(0, 12);
    throw std::runtime_error("quote arrived after scheduled minute");
  }
  auto quote = ParseObservation(raw, symbol, received);
  if (quote.rejection.empty()) {
    LOG_INFO() << "Quote parsed symbol=" << symbol << " minute=" << received.substr(0, 12) << " price_cents=" << quote.price << " volume=" << quote.volume;
    LOG_NOTICE() << "[PRICE] " << quote.price;
  } else {
    LOG_WARNING() << "Quote rejected symbol=" << symbol << " minute=" << received.substr(0, 12) << " volume=" << quote.volume << " reason=" << quote.rejection;
  }
  return quote;
}

std::string BarkDeviceKey(const std::string& destination,
                          const std::string& origin) {
  if (origin.empty()) {
    return {};
  }
  auto key = destination;
  if (key.find('/') != std::string::npos) {
    if (key.rfind(origin + "/", 0) != 0) {
      return {};
    }
    key.erase(0, origin.size() + 1);
    if (!key.empty() && key.back() == '/') {
      key.pop_back();
    }
  }
  if (key.size() > 128 ||
      key.find_first_not_of(
          "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_-") !=
          std::string::npos) {
    return {};
  }
  return key;
}

void PushNotification(std::string destination, std::string title,
                      std::string body, const std::string& origin) {
  auto key = BarkDeviceKey(destination, origin);
  if (key.empty()) {
    throw std::runtime_error("Invalid Bark destination");
  }
  std::string payload;
  try {
    payload =
        nlohmann::json{{"device_key", key}, {"title", title}, {"body", body}}
            .dump();
  } catch (const nlohmann::json::exception&) {
    throw std::runtime_error("invalid notification encoding");
  }
  LOG_INFO() << "[BARK] Sending notification title=\"" << title << "\" body_length=" << body.size();
  LOG_DEBUG() << "[BARK] Notification body: " << body;
#ifndef GRIDWEAVER_ASHARE_MARKET_TEST
  detail::ValidateReply(detail::RequestBody(origin + "/push", &payload));
  LOG_INFO() << "[BARK] Notification delivered title=\"" << title << "\"";
#else
  LOG_INFO() << "[BARK] Notification skipped (test mode)";
#endif
}

#ifdef GRIDWEAVER_ASHARE_MARKET_TEST
void RegisterTestConfig(detail::View symbol, int lower, int upper, int step) {
  std::lock_guard lock(g_config_mutex);
  g_test_configs[std::string(symbol)] = {lower, upper, step};
}
#endif

}  // namespace market
