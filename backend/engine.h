#ifndef GRIDWEAVER_ASHARE_BACKEND_ENGINE_H_
#define GRIDWEAVER_ASHARE_BACKEND_ENGINE_H_

#include <nlohmann/json.hpp>
#include <string>

namespace ash {
using Json = nlohmann::json;

Json CreateStrategy(Json config);

void ApplyQuote(Json& strategy, int cents, const std::string& time);

void CorrectTrade(Json& strategy, const Json& input);
}

#endif
