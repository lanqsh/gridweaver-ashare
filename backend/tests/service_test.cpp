#include "../service.h"

int main() {
  Service service(":memory:");
  auto state = ash::CreateStrategy({{"symbol", "sh600000"},
                                    {"lower", 900},
                                    {"upper", 1100},
                                    {"step", 20},
                                    {"quantity", 100},
                                    {"levels", 2},
                                    {"initial", 100}});

  for (int uid : {1, 2}) {
    Query(service.database(),
          "INSERT INTO users(id,name,hash,admin,bark) VALUES(?,?,'test',0,?)")
        .Bind(1, uid)
        .Bind(2, std::to_string(uid))
        .Bind(3, std::to_string(uid))
        .Next();
    Query(service.database(), "INSERT INTO strategies(uid,doc) VALUES(?,?)")
        .Bind(1, uid)
        .Bind(2, state.dump())
        .Next();
  }

  int calls = 0;
  int price = 1000;
  auto quote = [&](std::string, std::string) {
    ++calls;
    return market::Quote{price, 100, {}};
  };
  service.Tick("20261204093000", quote);
  service.Tick("20261204093030", quote);
  price = 975;
  service.Tick("20261204093100", quote);

  std::map<std::string, int> notices;
  while (service.Deliver([&](std::string key, std::string, std::string body) {
    if (body.empty()) {
      throw std::logic_error("missing recommendations");
    }
    ++notices[key];
  })) {
  }
  if (calls != 2 || notices["1"] != 2 || notices["2"] != 2) {
    throw std::runtime_error("quote or delivery deduplication failed");
  }

  Query rows(service.database(), "SELECT doc FROM strategies");
  while (rows.Next()) {
    auto doc = Json::parse(rows.Text(0));
    if (doc.at("estimated") != 400 || doc.at("confirmed") != 100 ||
        doc.at("sellable") != 100) {
      throw std::runtime_error("incorrect position");
    }
  }

  for (int minute = 32; minute <= 40; ++minute) {
    service.Tick("2026120409" + std::to_string(minute) + "00", quote);
  }
  int closure_calls = calls;
  service.Tick("20261204094100", quote);
  service.Tick("20261204130000", quote);
  if (calls != closure_calls) {
    throw std::runtime_error("requested quotes after market closure");
  }
  service.Tick("20261207093000", quote);
  if (calls != closure_calls + 1) {
    throw std::runtime_error("polling did not resume on the next trading day");
  }

  auto summary = state;
  summary["last_price"] = 1000;
  for (int price : {899, 900, 1100, 1101}) {
    summary["orders"].push_back({{"side", price < 1000 ? "buy" : "sell"},
                                 {"price", price},
                                 {"quantity", 100}});
  }
  service.Notify(1, state, summary, "Opening range test", true);
  Query report(service.database(),
               "SELECT body FROM outbox ORDER BY id DESC LIMIT 1");
  if (!report.Next()) throw std::runtime_error("missing opening summary");
  auto body = report.Text(0);
  if (body.find("Buy 9.00") == std::string::npos ||
      body.find("Sell 11.00") == std::string::npos ||
      body.find("8.99") != std::string::npos ||
      body.find("11.01") != std::string::npos) {
    throw std::runtime_error("incorrect opening price range");
  }
}
