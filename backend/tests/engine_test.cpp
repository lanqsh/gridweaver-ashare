#include "engine.h"

#include <stdexcept>

static void Require(bool ok) {
  if (!ok) {
    throw std::runtime_error("grid state mismatch");
  }
}

int main() {
  auto strategy = ash::CreateStrategy({{"symbol", "600000"},
                                       {"lower", 900},
                                       {"upper", 1100},
                                       {"step", 20},
                                       {"levels", 2},
                                       {"quantity", 100},
                                       {"initial", 0}});
  Require(strategy.at("orders").empty());
  ash::ApplyQuote(strategy, 1000, "20261204093000");
  Require(strategy.at("orders").size() == 2);
  Require(strategy.at("trades").at(0).at("kind") == "market" &&
          strategy.at("estimated") == 200 && strategy.at("sellable") == 0);
  ash::ApplyQuote(strategy, 975, "20261204093100");
  Require(strategy.at("estimated") == 500 && strategy.at("confirmed") == 0 &&
          strategy.at("sellable") == 0);

  auto edited = strategy;
  auto config = edited.at("config");
  config.update(ash::Json{{"step", 50}, {"levels", 1}, {"quantity", 200}});
  ash::UpdateConfig(edited, config);
  Require(edited.at("trades") == strategy.at("trades") &&
          edited.at("last_time") == strategy.at("last_time") &&
          edited.at("orders").size() == 1 &&
          edited.at("orders").front().at("price") == 950 &&
          edited.at("orders").front().at("quantity") == 200);
  ash::CorrectTrade(edited, {{"id", "2"}, {"side", "buy"}, {"level", 980},
                             {"price", 980}, {"quantity", 100}, {"status", "confirmed"}});
  ash::ApplyQuote(edited, 960, "20261204093200");
  Require(edited.at("confirmed") == 100 && edited.at("trades").size() == 3);
  ash::ApplyQuote(edited, 950, "20261204093300");
  Require(edited.at("trades").size() == 4 &&
          edited.at("trades").back().at("quantity") == 200);

  auto partial = strategy;
  ash::CorrectTrade(partial, {{"id", "2"},
                              {"side", "buy"},
                              {"level", 980},
                              {"price", 978},
                              {"quantity", 40},
                              {"status", "confirmed"}});
  Require(partial.at("confirmed") == 40 && partial.at("estimated") == 440);
  ash::ApplyQuote(partial, 975, "20261204093200");
  Require(partial.at("trades").size() == 3);

  ash::ApplyQuote(strategy, 1000, "20261204093200");
  Require(strategy.at("trades").size() == 3 && strategy.at("sellable") == 0);

  auto restarted = ash::Json::parse(strategy.dump());
  ash::ApplyQuote(restarted, 1000, "20261207093000");
  Require(restarted.at("sellable") == 500 &&
          restarted.at("orders").size() == 4);
  ash::ApplyQuote(restarted, 1020, "20261207093100");
  Require(restarted.at("estimated") == 400 && restarted.at("sellable") == 400);
  ash::ApplyQuote(restarted, 1040, "20261207093200");
  Require(restarted.at("estimated") == 500 && restarted.at("sellable") == 300 &&
          restarted.at("trades").back().at("kind") == "market");
  auto snapshot = restarted;
  ash::ApplyQuote(restarted, 1040, "20261207093200");
  Require(restarted == snapshot);
}
