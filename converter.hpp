#pragma once

#include <filesystem>
#include <string>

enum class Timing { Immediate, BottomUp, TopDown, Radial, Custom, Untimed };
enum class Operation { MergeTranslated, MergeFixed, SummonTranslated, SummonPlaced, SetBlock, RemoveBlock, TeleportOffset, TeleportExact, Kill };
struct Settings {
    std::string function = "minecraft:animate";
    std::string tag;
    double x = 0, y = 0, z = 0;
    double scale = 1;
    int interpolation = 100;
    Timing timing = Timing::BottomUp;
    Operation operation = Operation::MergeTranslated;
    double originX = 0, originY = 0, originZ = 0;
    double teleportX = 0, teleportY = 0, teleportZ = 0;
    int teleportDuration = 0;
    std::string expression = "floor(sqrt(x*x + y*y + z*z) + random(0, 2))";
};

std::string generate(const std::filesystem::path& source, const Settings& settings);
std::string outputName(const std::string& function);
