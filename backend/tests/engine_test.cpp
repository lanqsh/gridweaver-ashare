#include "engine.hpp"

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
                                       {"anchor", 1000},
                                       {"step", 20},
                                       {"levels", 2},
                                       {"quantity", 100},
                                       {"initial", 500}});
  ash::ApplyQuote(strategy, 1000, "20261204093000");
  Require(strategy.at("orders").size() == 2);
  ash::ApplyQuote(strategy, 975, "20261204093100");
  Require(strategy.at("estimated") == 600 && strategy.at("confirmed") == 500);

  auto partial = strategy;
  ash::CorrectTrade(partial, {{"id", "1"},
                              {"side", "buy"},
                              {"level", 980},
                              {"price", 978},
                              {"quantity", 40},
                              {"status", "confirmed"}});
  Require(partial.at("confirmed") == 540 && partial.at("estimated") == 540);
  ash::ApplyQuote(partial, 975, "20261204093200");
  Require(partial.at("trades").size() == 1);

  ash::ApplyQuote(strategy, 1000, "20261204093200");
  Require(strategy.at("trades").size() == 2 && strategy.at("estimated") == 500);
  ash::CorrectTrade(strategy, {{"id", "1"},
                               {"side", "buy"},
                               {"level", 980},
                               {"price", 980},
                               {"quantity", 100},
                               {"status", "missed"}});
  Require(strategy.at("trades").at(1).at("status") == "void" &&
          strategy.at("estimated") == 500);

  auto restarted = ash::Json::parse(strategy.dump());
  ash::ApplyQuote(restarted, 950, "20261204093300");
  Require(restarted.at("estimated") == 700);
  ash::ApplyQuote(restarted, 950, "20261204093300");
  Require(restarted.at("estimated") == 700);
}
