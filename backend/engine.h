#ifndef GRIDWEAVER_ASHARE_BACKEND_ENGINE_H_
#define GRIDWEAVER_ASHARE_BACKEND_ENGINE_H_

#include <nlohmann/json.hpp>
#include <string>

namespace ash {
using Json = nlohmann::json;

Json CreateStrategy(Json config);
void UpdateConfig(Json& strategy, Json config);
void UpgradeStrategy(Json& strategy);

void ApplyQuote(Json& strategy, int cents, const std::string& time,
                int previous_close = 0, int open = 0);

void CorrectTrade(Json& strategy, const Json& input);
}  // namespace ash

#endif
