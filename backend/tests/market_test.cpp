#include "../market.h"

#include <iostream>
#include <stdexcept>
#include <vector>

namespace {
void Check(bool condition, const char* reason) {
  if (!condition) {
    throw std::runtime_error(reason);
  }
}

template <class F>
void ExpectRejection(F action) {
  try {
    action();
  } catch (const std::runtime_error& e) {
    Check(std::string(e.what()).find("private-key") == std::string::npos,
          "secret disclosed");
    return;
  }
  throw std::runtime_error("expected rejection");
}

std::string SampleQuote(size_t field = 0, std::string value = "1",
                        bool shenzhen = false) {
  std::vector<std::string> f(43);
  f[0] = shenzhen ? "51" : "1";
  f[1] = "\xc6\xd6\xb7\xa2\x81\x7e";
  f[2] = shenzhen ? "000001" : "600000";
  f[3] = "10.29";
  f[6] = "340375";
  f[30] = "20261204111714";
  f.at(field) = value;
  std::string record = shenzhen ? "v_sz000001=\"" : "v_sh600000=\"";
  for (size_t i = 0; i < f.size(); ++i) {
    if (i) {
      record += '~';
    }
    record += f[i];
  }
  return record + "\";\r\n";
}

void CheckMarket() {
  using market::IsTradingMinute;
  using market::ParseQuote;
  using market::PushNotification;
  using market::ShanghaiTimestamp;
  namespace detail = market::detail;
  const std::string origin = "http://bark.example:8080";
  Check(market::BarkDeviceKey(origin + "/device-1/", origin) == "device-1",
        "full Bark URL with trailing slash");
  Check(market::BarkDeviceKey(origin + "/device-1", origin) == "device-1",
        "full Bark URL without trailing slash");
  for (auto suffix : {"/", "@other.example/key", "/key/extra", "/key?query"}) {
    Check(market::BarkDeviceKey(origin + suffix, origin).empty(), "invalid Bark URL");
  }
  for (auto s : {"20261204093000", "20261204113059", "20261204130000",
                 "20261204150059", "20240229100000"}) {
    Check(IsTradingMinute(s), "expected trading minute");
  }
  for (auto s :
       {"20261204092959", "20261204113100", "20261204125959", "20261204150100",
        "20261205100000", "20261206100000", "20260229100000", "20261204096000",
        "20261204100060", "2026120X100000", ""}) {
    Check(!IsTradingMinute(s), "unexpected trading minute");
  }

  constexpr auto kNow = "20261204111715";
  auto parse = [&](const std::string& s) {
    return ParseQuote(s, "sh600000", kNow);
  };
  Check(parse(SampleQuote()) == 1029, "Shanghai price");
  Check(ParseQuote(SampleQuote(0, "51", true), "sz000001", kNow) == 1029,
        "Shenzhen price");
  Check(parse(SampleQuote(3, "0.01")) == 1 &&
            parse(SampleQuote(3, "9.8")) == 980 &&
            parse(SampleQuote(3, "10")) == 1000,
        "decimal prices");
  Check(parse(SampleQuote(3, "21474836.47")) == 2147483647, "maximum price");
  Check(parse(SampleQuote(30, "20261204111615")) == 1029,
        "previous minute publication");

  for (auto price : {"", "0.00", "1.", ".25", "-1", "1e2", "NaN", "1.005",
                     "21474836.48", "9999999999999"}) {
    ExpectRejection([&] { parse(SampleQuote(3, price)); });
  }
  for (auto time : {"20261203111714", "20261204111614", "20261204111716",
                    "202612041117XX", "20261204092959"}) {
    ExpectRejection([&] { parse(SampleQuote(30, time)); });
  }
  for (auto quantity : {"", "000", "-1", "1e2"}) {
    ExpectRejection([&] { parse(SampleQuote(6, quantity)); });
  }
  ExpectRejection([&] { parse(SampleQuote(40, "S")); });
  ExpectRejection([&] { parse(SampleQuote(1, "\x81\x30")); });
  ExpectRejection([&] { parse(SampleQuote(2, "000001")); });
  ExpectRejection([&] { parse(SampleQuote(0, "51")); });
  ExpectRejection([&] { ParseQuote(SampleQuote(), "sz600000", kNow); });
  ExpectRejection([&] { parse(SampleQuote() + SampleQuote()); });
  ExpectRejection([&] { parse("v_sh600000=\"1~name~600000\";"); });
  ExpectRejection([&] { parse(""); });

  market::VolumeMonitor monitor;
  market::VolumeMonitor::Volumes volumes{{"sh600000", 0}, {"sz000001", 42}};
  auto closed = [&](int minute) {
    return monitor.IsClosed("2026120409" + std::to_string(minute) + "00",
                            volumes, 2);
  };
  for (int minute = 30; minute < 39; ++minute) {
    Check(!closed(minute), "closed before ten equal checks");
  }
  Check(closed(39), "ten equal checks across all symbols");
  ++volumes.at("sz000001");
  Check(!closed(40), "one changed volume reopens the market");
  volumes.erase("sh600000");
  for (int minute = 41; minute <= 51; ++minute) {
    Check(!closed(minute), "missing symbol counted as unchanged");
  }

  auto current = ShanghaiTimestamp();
  Check(current.size() == 14 && detail::IsDecimal(current),
        "Shanghai timestamp format");

  detail::ValidateReply(R"({"code":200,"message":"success"})");
  for (auto s :
       {"", "null", "[]", "{}", R"({"code":"200"})", R"({"code":200.5})",
        R"({"code":400,"message":"private-key"})"}) {
    ExpectRejection([&] { detail::ValidateReply(s); });
  }
  ExpectRejection([&] { PushNotification("private-key", "\xff", "message", origin); });
}
}  // namespace

int main() {
  try {
    CheckMarket();
    return 0;
  } catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
  }
}
