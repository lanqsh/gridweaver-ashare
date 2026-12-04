#include "engine.hpp"

#include <stdexcept>

static void Require(bool ok) {
  if (!ok) throw std::runtime_error("grid state mismatch");
}

int main() {
  auto s = ash::CreateStrategy({{"symbol", "600000"},
                                {"lower", 900},
                                {"upper", 1100},
                                {"anchor", 1000},
                                {"step", 20},
                                {"levels", 2},
                                {"quantity", 100},
                                {"initial", 500}});
  ash::ApplyQuote(s, 1000, "20261204093000");
  Require(s.at("orders").size() == 2);
  ash::ApplyQuote(s, 975, "20261204093100");
  Require(s.at("estimated") == 600 && s.at("confirmed") == 500);
  auto partial = s;
  ash::CorrectTrade(partial, {{"id", "1"},
                              {"side", "buy"},
                              {"level", 980},
                              {"price", 978},
                              {"quantity", 40},
                              {"status", "confirmed"}});
  Require(partial.at("confirmed") == 540 && partial.at("estimated") == 540);
  ash::ApplyQuote(partial, 975, "20261204093200");
  Require(partial.at("trades").size() == 1);
  ash::ApplyQuote(s, 1000, "20261204093200");
  Require(s.at("trades").size() == 2 && s.at("estimated") == 500);
  ash::CorrectTrade(s, {{"id", "1"},
                        {"side", "buy"},
                        {"level", 980},
                        {"price", 980},
                        {"quantity", 100},
                        {"status", "missed"}});
  Require(s.at("trades").at(1).at("status") == "void" &&
          s.at("estimated") == 500);
  auto restarted = ash::json::parse(s.dump());
  ash::ApplyQuote(restarted, 950, "20261204093300");
  Require(restarted.at("estimated") == 700);
  ash::ApplyQuote(restarted, 950, "20261204093300");
  Require(restarted.at("estimated") == 700);
}
