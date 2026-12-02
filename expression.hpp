#pragma once

#include <array>
#include <functional>
#include <random>
#include <string_view>

using Random = std::mt19937;
using Expression = std::function<double(const std::array<double, 3>&, Random&)>;
Expression parseExpression(std::string_view text);
