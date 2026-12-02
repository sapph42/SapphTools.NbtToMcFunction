#include "converter.hpp"
#include <zlib.h>

#include <chrono>
#include <fstream>
#include <stdexcept>

namespace {
void check(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

void number(std::string& nbt, unsigned value, int bytes = 4) {
    for (int i = bytes - 1; i >= 0; --i)
        nbt.push_back(static_cast<char>((value >> (8 * i)) & 255));
}

void name(std::string& nbt, const std::string& value) {
    number(nbt, static_cast<unsigned>(value.size()), 2);
    nbt += value;
}

void tag(std::string& nbt, char type, const std::string& key) {
    nbt.push_back(type);
    name(nbt, key);
}

std::string fixture() {
    std::string nbt;
    tag(nbt, 10, "");
    tag(nbt, 9, "palette");
    nbt.push_back(10);
    number(nbt, 1);
    tag(nbt, 8, "Name");
    name(nbt, "minecraft:oak_log");
    tag(nbt, 10, "Properties");
    tag(nbt, 8, "axis");
    name(nbt, "x");
    nbt.push_back(0);
    nbt.push_back(0);
    tag(nbt, 9, "blocks");
    nbt.push_back(10);
    number(nbt, 2);
    for (unsigned y : {0, 3}) {
        tag(nbt, 9, "pos");
        nbt.push_back(3);
        number(nbt, 3);
        number(nbt, 1);
        number(nbt, y);
        number(nbt, 2);
        tag(nbt, 3, "state");
        number(nbt, 0);
        nbt.push_back(0);
    }
    nbt.push_back(0);
    return nbt;
}
}

int main() {
    auto prefix = std::filesystem::temp_directory_path() /
        ("animation-test-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    std::filesystem::create_directory(prefix);
    struct Cleanup {
        std::filesystem::path path;
        ~Cleanup() { std::error_code error; std::filesystem::remove_all(path, error); }
    } cleanup{prefix};
    auto source = prefix / "plain.nbt";
    auto compressed = prefix / "compressed.nbt";
    auto bytes = fixture();
    {
        std::ofstream file(source, std::ios::binary);
        file.write(bytes.data(), bytes.size());
    }
    auto gzip = gzopen(compressed.string().c_str(), "wb");
    check(gzip != nullptr, "Could not create compressed fixture");
    auto written = gzwrite(gzip, bytes.data(), static_cast<unsigned>(bytes.size()));
    check(gzclose(gzip) == Z_OK && written == static_cast<int>(bytes.size()), "Fixture compression failed");

    Settings settings;
    settings.function = "build:house/reveal";
    settings.tag = "House";
    settings.scale = 2;
    auto commands = generate(source, settings);
    check(commands == generate(compressed, settings), "Raw and gzip outputs differ");
    check(commands.starts_with("execute if score Dataman count matches 0 run execute as @e[tag=1-0-2,tag=House]"),
          "Wrong start score or tags");
    check(commands.find("matches 3 run execute as @e[tag=1-3-2,tag=House]") != std::string::npos,
          "Wrong last block score or tags");
    check(commands.find("translation:[2f,6f,4f],scale:[2f,2f,2f]") != std::string::npos,
          "Wrong transform");
    check(commands.ends_with(
        "execute if score Dataman count matches ..3 run scoreboard players add Dataman count 1\n"
        "execute if score Dataman count matches ..3 run schedule function build:house/reveal 1\n"
        "execute if score Dataman count matches 4 run scoreboard players set Dataman count 0\n"),
        "Wrong footer");
    check(outputName(settings.function) == "reveal.mcfunction", "Wrong default filename");
    settings.timing = Timing::TopDown;
    check(generate(source, settings).starts_with("execute if score Dataman count matches 3 "),
          "Wrong top-down score");
    settings.timing = Timing::Immediate;
    check(generate(source, settings).ends_with("matches 1 run scoreboard players set Dataman count 0\n"),
          "Wrong immediate footer");
    settings.originX = 100;
    settings.originY = 70;
    settings.originZ = 300;
    settings.x = 4;
    settings.teleportX = 25;
    settings.teleportY = 80;
    settings.teleportZ = -2;
    settings.teleportDuration = 15;
    settings.timing = Timing::Untimed;
    auto verify = [&](Operation operation, const std::string& expected) {
        settings.operation = operation;
        const auto actual = generate(source, settings);
        check(actual.starts_with(expected + "\n"), actual.c_str());
        check(actual.ends_with("matches 1 run scoreboard players set Dataman count 0\n"),
              "Untimed output did not include a zero-score footer");
    };
    const std::string rotations = "{left_rotation:[0f,0f,0f,1f],right_rotation:[0f,0f,0f,1f],translation:";
    const std::string property = ",block_state:{Name:\"minecraft:oak_log\",Properties:{axis:\"x\"}}}";
    verify(Operation::MergeTranslated, "execute as @e[tag=1-0-2,tag=House] run data merge entity @s "
           "{start_interpolation:-1,interpolation_duration:100,transformation:" +
           rotations + "[10f,0f,4f],scale:[2f,2f,2f]}}");
    verify(Operation::MergeFixed, "execute as @e[tag=1-0-2,tag=House] run data merge entity @s "
           "{start_interpolation:-1,interpolation_duration:100,transformation:" +
           rotations + "[4f,0f,0f],scale:[2f,2f,2f]}}");
    const std::string display = " {teleport_duration:15,Tags:[\"1-0-2\",\"House\"],transformation:";
    verify(Operation::SummonTranslated, "summon block_display 100.00 70.00 300.00" +
           display + rotations + "[10f,0f,4f],scale:[2f,2f,2f]}" + property);
    verify(Operation::SummonPlaced, "summon block_display 102.00 70.00 304.00" +
           display + rotations + "[0f,0f,0f],scale:[2f,2f,2f]}" + property);
    verify(Operation::SetBlock, "setblock 101 70 302 minecraft:oak_log[axis=x]");
    verify(Operation::RemoveBlock, "setblock 101 70 302 minecraft:air");
    verify(Operation::TeleportOffset, "teleport @e[tag=1-0-2,tag=House] 101.000000000 70.000000000 302.000000000");
    verify(Operation::TeleportExact, "teleport @e[tag=1-0-2,tag=House] 25.000000000 80.000000000 -2.000000000");
    verify(Operation::Kill, "kill @e[tag=1-0-2,tag=House]");

    settings.timing = Timing::Custom;
    settings.expression = "floor(sqrt(x*x + z*z)) + y*2 + random(1,1)";
    auto custom = generate(compressed, settings);
    check(custom.starts_with("execute if score Dataman count matches 3 run kill "), "Wrong first custom score");
    check(custom.find("matches 9 run kill") != std::string::npos, "Wrong second custom score");
    check(custom.ends_with("matches 10 run scoreboard players set Dataman count 0\n"), "Wrong custom maximum");

    auto reject = [&](const std::filesystem::path& path) {
        try {
            generate(path, settings);
        } catch (const std::runtime_error&) {
            return;
        }
        throw std::runtime_error("Invalid NBT or timing expression accepted");
    };
    settings.expression = "sqrt(-1)";
    reject(source);
    settings.expression = "random(2, 1)";
    reject(source);
    settings.expression = "floor(1";
    reject(source);
    settings.timing = Timing::BottomUp;
    auto invalid = prefix / "truncated.nbt";
    std::ofstream(invalid, std::ios::binary).put(10);
    reject(invalid);
}
