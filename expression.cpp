#include "expression.hpp"

#include <charconv>
#include <cmath>
#include <stdexcept>
#include <string>
#include <utility>

namespace {
class Parser {
public:
    explicit Parser(std::string_view text) : rest(text) {}

    Expression parse() {
        if (rest.size() > 256) fail("expression exceeds 256 characters");
        auto result = sum();
        whitespace();
        if (!rest.empty()) fail("unexpected text");
        return result;
    }
private:
    std::string_view rest;

    [[noreturn]] void fail(const char* message) {
        throw std::runtime_error(std::string("Timing expression: ") + message);
    }
    void whitespace() {
        while (!rest.empty() && (rest.front() == ' ' || rest.front() == '\t')) rest.remove_prefix(1);
    }
    bool take(char value) {
        whitespace();
        if (rest.empty() || rest.front() != value) return false;
        rest.remove_prefix(1);
        return true;
    }
    void expect(char value) {
        if (!take(value)) fail("missing delimiter");
    }

    template<class Operator>
    Expression combine(Expression left, Expression right, Operator operation) {
        return [left = std::move(left), right = std::move(right), operation](const auto& p, auto& rng) {
            const auto a = left(p, rng);
            const auto b = right(p, rng);
            return operation(a, b, rng);
        };
    }
    Expression sum() {
        auto value = product();
        for (;;) {
            if (take('+')) value = combine(std::move(value), product(), [](double a, double b, auto&) { return a + b; });
            else if (take('-')) value = combine(std::move(value), product(), [](double a, double b, auto&) { return a - b; });
            else return value;
        }
    }
    Expression product() {
        auto value = term();
        for (;;) {
            if (take('*')) value = combine(std::move(value), term(), [](double a, double b, auto&) { return a * b; });
            else if (take('/')) value = combine(std::move(value), term(), [](double a, double b, auto&) { return a / b; });
            else return value;
        }
    }
    Expression term() {
        if (take('+')) return term();
        if (take('-')) {
            auto value = term();
            return [value = std::move(value)](const auto& p, auto& rng) { return -value(p, rng); };
        }
        if (take('(')) {
            auto value = sum();
            expect(')');
            return value;
        }
        if (rest.empty()) fail("expected a value");
        const auto start = rest;
        while (!rest.empty() && rest.front() >= 'a' && rest.front() <= 'z') rest.remove_prefix(1);
        const auto name = start.substr(0, start.size() - rest.size());
        if (name == "x" || name == "y" || name == "z") {
            auto axis = name.front() - 'x';
            return [axis](const auto& p, auto&) { return p[axis]; };
        }
        if (!name.empty()) {
            expect('(');
            auto first = sum();
            if (name == "random" || name == "min" || name == "max") {
                expect(',');
                auto second = sum();
                expect(')');
                return combine(std::move(first), std::move(second), [name = std::string(name)](double a, double b, auto& rng) {
                    if (name == "min") return std::fmin(a, b);
                    if (name == "max") return std::fmax(a, b);
                    if (!std::isfinite(a) || !std::isfinite(b) || a > b || !std::isfinite(b - a))
                        throw std::runtime_error("Timing expression: invalid random bounds");
                    return std::uniform_real_distribution<double>(a, b)(rng);
                });
            }
            expect(')');
            if (name != "floor" && name != "ceil" && name != "sqrt" && name != "abs")
                fail("unknown function");
            return [first = std::move(first), name = std::string(name)](const auto& p, auto& rng) {
                const auto value = first(p, rng);
                if (name == "floor") return std::floor(value);
                if (name == "ceil") return std::ceil(value);
                if (name == "sqrt") return std::sqrt(value);
                return std::abs(value);
            };
        }
        double value;
        auto [end, error] = std::from_chars(rest.data(), rest.data() + rest.size(), value);
        if (error != std::errc{} || !std::isfinite(value)) fail("expected a finite number, variable or function");
        rest.remove_prefix(end - rest.data());
        return [value](const auto&, auto&) { return value; };
    }
};
}

Expression parseExpression(std::string_view text) { return Parser(text).parse(); }
