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
