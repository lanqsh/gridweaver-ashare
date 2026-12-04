#include "../service.hpp"

int main() {
  Service svc(":memory:");
  auto state = ash::CreateStrategy({{"symbol", "sh600000"},
                                    {"lower", 900},
                                    {"upper", 1100},
                                    {"step", 20},
                                    {"anchor", 1000},
                                    {"quantity", 100},
                                    {"levels", 2},
                                    {"initial", 100}});
  for (int uid : {1, 2}) {
    Query(svc.db,
          "INSERT INTO users(id,name,hash,admin,bark) VALUES(?,?,'test',0,?)")
        .Bind(1, uid)
        .Bind(2, std::to_string(uid))
        .Bind(3, std::to_string(uid))
        .Next();
    Query(svc.db, "INSERT INTO strategies(uid,doc) VALUES(?,?)")
        .Bind(1, uid)
        .Bind(2, state.dump())
        .Next();
  }
  int calls = 0, price = 1000;
  auto quote = [&](std::string, std::string) {
    ++calls;
    return price;
  };
  svc.Tick("20261204093000", quote);
  svc.Tick("20261204093030", quote);
  price = 975;
  svc.Tick("20261204093100", quote);
  std::map<std::string, int> notices;
  while (svc.Deliver([&](std::string key, std::string, std::string body) {
    if (body.empty()) throw std::logic_error("missing recommendations");
    ++notices[key];
  })) {
  }
  if (calls != 2 || notices["1"] != 2 || notices["2"] != 2)
    throw std::runtime_error("quote or delivery deduplication failed");
  Query rows(svc.db, "SELECT doc FROM strategies");
  while (rows.Next()) {
    auto doc = Json::parse(rows.Text(0));
    if (doc.at("estimated") != 200 || doc.at("confirmed") != 100)
      throw std::runtime_error("incorrect position");
  }
}
