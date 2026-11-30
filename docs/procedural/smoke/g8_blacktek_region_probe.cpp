// Isolated region counts from BlackTek's IOMap. The server entry point is never called.
#include "configmanager.h"
#include "iomap.h"
#include "item.h"
#include "map.h"
#include "otpch.h"
#include "tile.h"

#include <array>
#include <charconv>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string_view>

namespace {
    namespace fs = std::filesystem;
    constexpr auto maxCoordinate = std::numeric_limits<uint16_t>::max();
    constexpr auto floorCount = static_cast<uint32_t>(BlackTek::World::MaxLayers);

    struct FloorCounts {
        uint64_t tiles = 0;
        uint64_t ground = 0;
        uint64_t items = 0;
    };

    uint32_t parseNumber(std::string_view text, std::string_view name)
    {
        uint32_t value;
        const auto end = text.data() + text.size();
        const auto [next, error] = std::from_chars(text.data(), end, value);
        if (error != std::errc {} || next != end) {
            throw std::runtime_error(std::string(name) + " must be an unsigned integer");
        }
        return value;
    }

    void readRegion(
        const char* datPath, const fs::path& mapPath, uint32_t x, uint32_t y, uint32_t width, uint32_t height, uint32_t zMin, uint32_t zMax,
        std::array<FloorCounts, floorCount>& counts
    )
    {
        if (!Item::items.loadFromDat(datPath)) {
            throw std::runtime_error("could not load Tibia.dat");
        }
        if (!g_config.SetString(ConfigManager::MAP_NAME, "g8-private")) {
            throw std::runtime_error("private map name rejected");
        }

        // The map's tiles release their references before the resource and its buffer die.
        std::vector<std::byte> buffer;
        std::optional<std::pmr::monotonic_buffer_resource> block;
        const auto map = std::make_unique<Map>();
        IOMap loader;
        const auto loaded = loader.loadMap(map.get(), mapPath, buffer, block);
        if (!loaded) {
            throw std::runtime_error(
                "IOMap error " + std::to_string(static_cast<unsigned>(loaded.error())) + ": " + loader.getLastErrorString()
            );
        }

        for (auto z = zMin; z <= zMax; ++z) {
            auto& floor = counts[z];
            for (auto tileY = y; tileY < y + height; ++tileY) {
                for (auto tileX = x; tileX < x + width; ++tileX) {
                    const auto& tile = map->getTile(static_cast<uint16_t>(tileX), static_cast<uint16_t>(tileY), static_cast<uint8_t>(z));
                    if (tile) {
                        ++floor.tiles;
                        floor.ground += static_cast<bool>(tile->getGround());
                        floor.items += tile->getItemCount();
                    }
                }
            }
        }
    }

    void runProbe(int argc, char** argv)
    {
        if (argc != 9) {
            throw std::runtime_error("expected DAT MAP X Y WIDTH HEIGHT ZMIN ZMAX");
        }
        const auto root = fs::canonical(fs::current_path());
        if (!fs::is_regular_file(root / ".g8-ots-probe")) {
            throw std::runtime_error("private probe guard missing");
        }
        const auto mapPath = fs::weakly_canonical(argv[2]);
        const auto relativeMap = mapPath.lexically_relative(root);
        if (relativeMap.empty() || *relativeMap.begin() == ".." || !fs::is_regular_file(mapPath)) {
            throw std::runtime_error("expected a regular map file inside the current directory");
        }

        const auto x = parseNumber(argv[3], "X");
        const auto y = parseNumber(argv[4], "Y");
        const auto width = parseNumber(argv[5], "WIDTH");
        const auto height = parseNumber(argv[6], "HEIGHT");
        const auto zMin = parseNumber(argv[7], "ZMIN");
        const auto zMax = parseNumber(argv[8], "ZMAX");
        if (x > maxCoordinate || y > maxCoordinate || width == 0 || height == 0 || width - 1 > maxCoordinate - x
            || height - 1 > maxCoordinate - y || zMin > zMax || zMax >= floorCount) {
            throw std::runtime_error("rectangle or floor range exceeds map bounds");
        }

        std::array<FloorCounts, floorCount> counts {};
        readRegion(argv[1], mapPath, x, y, width, height, zMin, zMax, counts);
        std::cout << "LOAD_OK\n";
        for (auto z = zMin; z <= zMax; ++z) {
            const auto& [tiles, ground, items] = counts[z];
            std::cout << "FLOOR\t" << z << '\t' << tiles << '\t' << ground << '\t' << items << '\n';
        }
        std::cout << "DONE\n";
    }
} // namespace

int main(int argc, char** argv)
{
    try {
        runProbe(argc, argv);
        std::cout.flush();
        std::cerr.flush();
        std::_Exit(EXIT_SUCCESS); // Skip teardown of server globals that never went through startup.
    } catch (const std::exception& error) {
        std::cout << "LOAD_FAIL " << error.what() << std::endl;
        std::cerr.flush();
        std::_Exit(EXIT_FAILURE);
    }
}
