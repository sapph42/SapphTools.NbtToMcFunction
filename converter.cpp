#include "converter.hpp"
#include "expression.hpp"
#include <zlib.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <iomanip>
#include <limits>
#include <locale>
#include <map>
#include <memory>
#include <random>
#include <regex>
#include <sstream>
#include <stdexcept>
#include <vector>

namespace {
struct Tag {
    unsigned type = 0;
    int32_t integer = 0;
    std::string string;
    std::vector<Tag> children;
    std::map<std::string, Tag> fields;

    const Tag& field(const char* name, unsigned expected) const {
        auto entry = fields.find(name);
        if (entry == fields.end() || entry->second.type != expected)
            throw std::runtime_error(std::string("Missing or invalid NBT field: ") + name);
        return entry->second;
    }
};

class Reader {
public:
    explicit Reader(const std::vector<unsigned char>& bytes) : bytes(bytes) {}

    Tag root() {
        if (number(1) != 10) throw std::runtime_error("Expected an NBT root compound");
        name();
        Tag result = payload(10, 0);
        if (cursor != bytes.size()) throw std::runtime_error("Unexpected data after NBT root");
        return result;
    }

private:
    const std::vector<unsigned char>& bytes;
    size_t cursor = 0;
    size_t nodes = 0;

    void require(size_t count) const {
        if (count > bytes.size() - cursor) throw std::runtime_error("Truncated NBT file");
    }

    uint32_t number(unsigned width) {
        require(width);
        uint32_t value = 0;
        for (unsigned i = 0; i < width; ++i) value = (value << 8) | bytes[cursor++];
        return value;
    }

    std::string name() {
        auto count = number(2);
        require(count);
        std::string value(reinterpret_cast<const char*>(bytes.data() + cursor), count);
        cursor += count;
        return value;
    }

    uint32_t length() {
        auto count = number(4);
        if (count > INT32_MAX) throw std::runtime_error("Invalid NBT array or list length");
        return count;
    }

    void skip(size_t count) {
        require(count);
        cursor += count;
    }

    Tag payload(unsigned type, unsigned depth) {
        if (depth > 64 || ++nodes > 1000000) throw std::runtime_error("NBT structure exceeds parser limits");
        Tag tag;
        tag.type = type;
        switch (type) {
        case 1: skip(1); break;
        case 2: skip(2); break;
        case 3: tag.integer = std::bit_cast<int32_t>(number(4)); break;
        case 4: case 6: skip(8); break;
        case 5: skip(4); break;
        case 7: skip(length()); break;
        case 8: tag.string = name(); break;
        case 9: {
            auto element = number(1);
            auto count = length();
            if (element > 12 || (element == 0 && count != 0) || count > 1000000 - nodes)
                throw std::runtime_error("Invalid or oversized NBT list");
            for (uint32_t i = 0; i < count; ++i) tag.children.push_back(payload(element, depth + 1));
            break;
        }
        case 10:
            while (auto member = number(1)) {
                auto key = name();
                if (!tag.fields.emplace(std::move(key), payload(member, depth + 1)).second)
                    throw std::runtime_error("Duplicate NBT field");
            }
            break;
        case 11: skip(size_t{4} * length()); break;
        case 12: skip(size_t{8} * length()); break;
        default: throw std::runtime_error("Unknown NBT tag");
        }
        return tag;
    }
};

std::vector<unsigned char> readFile(const std::filesystem::path& source) {
#ifdef _WIN32
    auto file = gzopen_w(source.c_str(), "rb");
#else
    auto file = gzopen(source.c_str(), "rb");
#endif
    if (!file) throw std::runtime_error("Could not open the NBT file");
    std::unique_ptr<gzFile_s, decltype(&gzclose)> handle(file, gzclose);
    std::array<unsigned char, 16384> chunk;
    std::vector<unsigned char> bytes;
    int count;
    while ((count = gzread(file, chunk.data(), static_cast<unsigned>(chunk.size()))) > 0) {
        if (bytes.size() + count > 64 * 1024 * 1024)
            throw std::runtime_error("NBT file exceeds the 64 MiB decompressed size limit");
        bytes.insert(bytes.end(), chunk.begin(), chunk.begin() + count);
    }
    int status;
    gzerror(file, &status);
    if (count < 0 || (status != Z_OK && status != Z_STREAM_END))
        throw std::runtime_error("Could not decompress the NBT file");
    return bytes;
}

using Position = std::array<int32_t, 3>;

std::string coordinateTag(const Position& p) {
    return std::to_string(p[0]) + "-" + std::to_string(p[1]) + "-" + std::to_string(p[2]);
}
}

std::string outputName(const std::string& function) {
    static const std::regex pattern(R"(([a-z0-9_.-]+:)?[a-z0-9_.-]+(/[a-z0-9_.-]+)*)");
    if (!std::regex_match(function, pattern))
        throw std::runtime_error("Enter a Minecraft function ID such as build:house/reveal");
    const auto basename = function.substr(function.find_last_of(":/") + 1);
    auto stem = basename.substr(0, basename.find('.'));
    static const std::regex reserved(R"((con|prn|aux|nul|com[0-9]|lpt[0-9]))");
    if (basename == "." || basename == ".." || std::regex_match(stem, reserved))
        throw std::runtime_error("Choose a function ID with a Windows-compatible final name");
    return basename + ".mcfunction";
}

std::string generate(const std::filesystem::path& source, const Settings& settings) {
    outputName(settings.function);
    static const std::regex tagPattern("[A-Za-z0-9_.+-]*");
    if (!std::regex_match(settings.tag, tagPattern))
        throw std::runtime_error("Entity tag must contain only letters, digits, underscore, dot, plus or hyphen");
    for (double value : {settings.x, settings.y, settings.z, settings.scale, settings.originX, settings.originY, settings.originZ,
                         settings.teleportX, settings.teleportY, settings.teleportZ}) {
        if (!std::isfinite(value) || std::abs(value) > std::numeric_limits<float>::max())
            throw std::runtime_error("Invalid translation or scale");
    }
    if (settings.interpolation < 0) throw std::runtime_error("Interpolation must be nonnegative");

    if (settings.teleportDuration < 0 || settings.teleportDuration > 59)
        throw std::runtime_error("Teleport duration must be between 0 and 59 ticks");

    const auto bytes = readFile(source);
    const auto root = Reader(bytes).root();
    const auto& blocks = root.field("blocks", 9).children;
    const Tag* palette;
    if (root.fields.contains("palette")) {
        palette = &root.field("palette", 9);
    } else {
        const auto& palettes = root.field("palettes", 9).children;
        if (palettes.empty() || palettes.front().type != 9)
            throw std::runtime_error("Expected at least one structure palette");
        palette = &palettes.front();
    }
    std::vector<Position> positions;
    int32_t top = INT32_MIN;
    std::vector<const Tag*> states;
    for (const auto& block : blocks) {
        const auto& pos = block.field("pos", 9).children;
        const auto state = block.field("state", 3).integer;
        if (state < 0 || static_cast<size_t>(state) >= palette->children.size())
            throw std::runtime_error("Block state is outside the structure palette");
        palette->children[state].field("Name", 8);
        if (pos.size() != 3 || std::any_of(pos.begin(), pos.end(), [](const Tag& tag) { return tag.type != 3; }))
            throw std::runtime_error("Expected three integer block coordinates");
        positions.push_back({pos[0].integer, pos[1].integer, pos[2].integer});
        top = std::max(top, pos[1].integer);
        states.push_back(&palette->children[state]);
    }
    if (positions.empty()) throw std::runtime_error("The structure contains no blocks");

    std::ostringstream result;
    result.imbue(std::locale::classic());
    result << std::setprecision(std::numeric_limits<float>::max_digits10);
    std::mt19937 random(std::random_device{}());
    std::uniform_real_distribution<double> jitter(0, 2);
    int maxScore = 0;
    const auto expression = settings.timing == Timing::Custom ? parseExpression(settings.expression) : Expression{};
    const std::array<double, 3> origin{settings.originX, settings.originY, settings.originZ};
    const std::array<double, 3> offset{settings.x, settings.y, settings.z};
    const std::array<double, 3> target{settings.teleportX, settings.teleportY, settings.teleportZ};
    const std::array<double, 3> zero{};
    const std::array<double, 3> scale{settings.scale, settings.scale, settings.scale};
    static const std::regex blockId(R"([a-z0-9_.-]+:[a-z0-9_./-]+)");
    static const std::regex propertyToken("[a-z0-9_+-]+");
    auto vector = [&](const std::array<double, 3>& values) {
        result << '[';
        for (size_t axis = 0; axis < values.size(); ++axis) {
            if (std::abs(values[axis]) > std::numeric_limits<float>::max())
                throw std::runtime_error("Transformation exceeds the Minecraft float range");
            if (axis != 0) result << ',';
            result << static_cast<float>(values[axis]) << 'f';
        }
        result << ']';
    };
    auto transformation = [&](const std::array<double, 3>& translation) {
        result << "{left_rotation:[0f,0f,0f,1f],right_rotation:[0f,0f,0f,1f],translation:";
        vector(translation);
        result << ",scale:";
        vector(scale);
        result << '}';
    };
    auto coordinates = [&](const std::array<double, 3>& values, int precision) {
        // Coordinates use decimal notation; command parsers need no exponent.
        result << std::fixed << std::setprecision(precision) << values[0] << ' ' << values[1] << ' ' << values[2]
               << std::defaultfloat << std::setprecision(std::numeric_limits<float>::max_digits10);
    };
    for (size_t index = 0; index < positions.size(); ++index) {
        const auto& p = positions[index];
        const auto& state = *states[index];
        double tick = 0;
        switch (settings.timing) {
        case Timing::Untimed: case Timing::Immediate: break;
        case Timing::BottomUp: tick = p[1]; break;
        case Timing::TopDown: tick = double(top) - p[1]; break;
        case Timing::Radial: tick = std::floor(std::hypot(double(p[0]), double(p[1]), double(p[2])) + jitter(random)); break;
        case Timing::Custom: tick = std::floor(expression({double(p[0]), double(p[1]), double(p[2])}, random)); break;
        }
        if (!std::isfinite(tick) || tick < 0 || tick >= INT32_MAX)
            throw std::runtime_error("Timing must produce finite scores from 0 through 2147483646");
        const int score = static_cast<int>(tick);
        maxScore = std::max(maxScore, score);
        if (settings.timing != Timing::Untimed)
            result << "execute if score Dataman count matches " << score << " run ";

        std::array<double, 3> translation, placed, world;
        for (size_t axis = 0; axis < p.size(); ++axis) {
            translation[axis] = (offset[axis] + p[axis]) * settings.scale;
            placed[axis] = origin[axis] + p[axis] * settings.scale;
            world[axis] = origin[axis] + p[axis];
        }
        const auto coordinate = coordinateTag(p);
        auto selector = [&] {
            result << "@e[tag=" << coordinate;
            if (!settings.tag.empty()) result << ",tag=" << settings.tag;
            result << ']';
        };
        auto block = [&](bool snbt) {
            const auto& name = state.field("Name", 8).string;
            if (!std::regex_match(name, blockId)) throw std::runtime_error("Invalid palette block ID");
            if (snbt) result << "{Name:\"" << name << '\"';
            else result << name;
            auto props = state.fields.find("Properties");
            if (props != state.fields.end()) {
                if (props->second.type != 10) throw std::runtime_error("Invalid palette Properties compound");
                if (!props->second.fields.empty()) {
                    result << (snbt ? ",Properties:{" : "[");
                    bool first = true;
                    for (const auto& [key, value] : props->second.fields) {
                        if (value.type != 8 || !std::regex_match(key, propertyToken) ||
                            !std::regex_match(value.string, propertyToken))
                            throw std::runtime_error("Invalid palette property");
                        if (!first) result << ',';
                        first = false;
                        if (snbt) result << key << ":\"" << value.string << '\"';
                        else result << key << '=' << value.string;
                    }
                    result << (snbt ? '}' : ']');
                }
            }
            if (snbt) result << '}';
        };
        switch (settings.operation) {
        case Operation::MergeTranslated:
        case Operation::MergeFixed:
            result << "execute as ";
            selector();
            result << " run data merge entity @s {start_interpolation:-1,interpolation_duration:"
                   << settings.interpolation << ",transformation:";
            transformation(settings.operation == Operation::MergeTranslated ? translation : offset);
            result << '}';
            break;
        case Operation::SummonTranslated:
        case Operation::SummonPlaced:
            result << "summon block_display ";
            coordinates(settings.operation == Operation::SummonTranslated ? origin : placed, 2);
            result << " {teleport_duration:" << settings.teleportDuration << ",Tags:[\"" << coordinate << '\"';
            if (!settings.tag.empty()) result << ",\"" << settings.tag << '\"';
            result << "],transformation:";
            transformation(settings.operation == Operation::SummonTranslated ? translation : zero);
            result << ",block_state:";
            block(true);
            result << '}';
            break;
        case Operation::SetBlock:
        case Operation::RemoveBlock:
            result << "setblock ";
            for (size_t axis = 0; axis < world.size(); ++axis) {
                if (world[axis] != std::floor(world[axis]) || world[axis] < INT32_MIN || world[axis] > INT32_MAX)
                    throw std::runtime_error("Set and remove block require integer world coordinates");
                result << static_cast<int32_t>(world[axis]) << ' ';
            }
            if (settings.operation == Operation::SetBlock) block(false);
            else result << "minecraft:air";
            break;
        case Operation::TeleportOffset:
        case Operation::TeleportExact:
            result << "teleport ";
            selector();
            result << ' ';
            coordinates(settings.operation == Operation::TeleportOffset ? world : target, 9);
            break;
        case Operation::Kill:
            result << "kill ";
            selector();
            break;
        }
        result << '\n';
    }
    result << "execute if score Dataman count matches .." << maxScore << " run scoreboard players add Dataman count 1\n"
           << "execute if score Dataman count matches .." << maxScore << " run schedule function " << settings.function << " 1\n"
           << "execute if score Dataman count matches " << maxScore + 1 << " run scoreboard players set Dataman count 0\n";
    return result.str();
}
