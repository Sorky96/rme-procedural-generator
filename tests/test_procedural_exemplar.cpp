// SPDX-License-Identifier: GPL-3.0-or-later
#include "procedural/core/copy_guard.h"
#include "procedural/core/exemplar.h"
#include "procedural/core/level_repair.h"
#include "procedural/core/style_profile.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <iostream>
#include <set>
#include <stdexcept>

using namespace rme::procedural;
namespace {
    void require(bool ok, const char* message)
    {
        if (!ok) {
            throw std::runtime_error(message);
        }
    }

    Exemplar fixture()
    {
        Exemplar sample {
            64,
            64,
            {{"grass", 100, true, 0}, {"water", 101, true, 4}, {"item planks", 102, false, 255}},
            {{1}, {1, {200, 201}}, {1, {202}}, {2}, {2, {203}}, {3, {204}}}
        };
        for (uint32_t y = 0; y < sample.height; ++y) {
            for (uint32_t x = 0; x < sample.width; ++x) {
                const auto v = (x * 53 + y * 31 + x * y * 19) % 97;
                if (x == 26 || x == 27) {
                    sample.cells.push_back(6);
                } else if ((x + y / 3) % 23 < 9) {
                    sample.cells.push_back(v < 14 ? 5 : 4);
                } else {
                    sample.cells.push_back(v < 3 ? 3 : v < 33 ? 2 : 1);
                }
            }
        }
        return sample;
    }

    void format(const Exemplar& sample)
    {
        StyleProfile old;
        old.client = "10.98";
        old.otbSha256 = std::string(64, 'a');
        old.datSha256 = std::string(64, 'b');
        const auto legacy = serializeProfile(old).value();
        require(serializeProfile(parseProfile(legacy).value()).value() == legacy, "legacy bytes changed");
        old.exemplar = sample;
        const auto text = serializeProfile(old).value();
        require(parseProfile(text).value() == old && text.starts_with(legacy), "profile round trip");
        auto encoded = encodeExemplar(sample);
        require(decodeExemplar(encoded) == sample, "exemplar round trip");
        require(!decodeExemplar(encoded + "00") && !decodeExemplar(encoded.substr(0, encoded.size() - 2)), "payload length validation");
        encoded.replace(encoded.size() - 4, 4, "ffff");
        require(!decodeExemplar(encoded), "invalid label reference accepted");
        auto bad = sample;
        bad.labels.front().items[1] = 123;
        require(!validExemplar(bad), "stack gap accepted");
        bad = sample;
        bad.width = 513;
        require(!validExemplar(bad), "oversized sample accepted");
        const std::array parts {&sample, &sample};
        const auto atlas = mergeExemplars(parts).value();
        require(atlas.height == 130 && atlas.labels == sample.labels && atlas.grounds == sample.grounds, "atlas dictionaries");
        require(std::ranges::equal(sample.cells, std::span(atlas.cells).last(sample.cells.size())), "second rectangle missing");
    }

    using Pattern = std::array<uint16_t, 9>;
    Pattern pattern(std::span<const uint16_t> ground, size_t width, size_t x, size_t y)
    {
        Pattern p;
        for (size_t row = 0; row < 3; ++row) {
            std::copy_n(ground.begin() + (y + row) * width + x, 3, p.begin() + 3 * row);
        }
        return p;
    }

    void synthesis(const Exemplar& sample)
    {
        const GenerationRegion region {104, 312, 7, 512, 512};
        const auto start = std::chrono::steady_clock::now();
        const auto grid = synthesizeExample(sample, region, 1729).value();
        const auto ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
        std::cout << "512 x 512 synthesis: " << ms << " ms\n";
        require(grid == synthesizeExample(sample, region, 1729).value(), "seed is not deterministic");
        require(grid != synthesizeExample(sample, region, 1730).value(), "seed has no effect");
        auto shifted = region;
        shifted.x += 8;
        require(grid != synthesizeExample(sample, shifted, 1729).value(), "absolute origin has no effect");
        std::vector<uint8_t> mask(grid.grounds.size(), 1), protectedCells(mask.size());
        mask[0] = 0;
        protectedCells[1] = 1;
        const auto masked = synthesizeExample(sample, region, 1729, mask, protectedCells).value();
        require(!masked.grounds[0] && !masked.labels[0] && !masked.grounds[1] && !masked.labels[1], "mask or protection ignored");
        std::stop_source cancelled;
        cancelled.request_stop();
        require(synthesizeExample(sample, region, 1729, {}, {}, cancelled.get_token()).error() == ExampleError::Cancelled, "stop ignored");
        const auto copy = assessExampleCopy(sample, region, grid.grounds).value();
        require(copy.state == CopyState::Clear, "I53 did not clear synthesized output");

        std::vector<uint16_t> source;
        std::array<size_t, 4> sourceCounts {}, targetCounts {};
        std::array<size_t, 7> sourceLabels {}, targetLabels {};
        for (const auto label : sample.cells) {
            const auto ground = sample.labels[label - 1].ground;
            source.push_back(ground);
            ++sourceCounts[ground];
            ++sourceLabels[label];
        }
        for (size_t cell = 0; cell < grid.labels.size(); ++cell) {
            const auto label = grid.labels[cell], ground = grid.grounds[cell];
            require(sample.labels[label - 1].ground == ground, "stack selected for wrong ground");
            ++targetCounts[ground];
            ++targetLabels[label];
        }
        for (size_t i = 1; i < sourceLabels.size(); ++i) {
            const auto ground = sample.labels[i - 1].ground;
            const auto expected = double(sourceLabels[i]) * targetCounts[ground] / sourceCounts[ground];
            require(
                targetLabels[i] && std::abs(double(targetLabels[i]) - expected) < targetCounts[ground] * 0.02, "stack frequencies drifted"
            );
        }
        for (size_t i = 1; i < sourceCounts.size(); ++i) {
            const auto expected = double(sourceCounts[i]) * grid.grounds.size() / source.size();
            require(std::abs(double(targetCounts[i]) - expected) < grid.grounds.size() * 0.02, "ground frequencies drifted");
        }
        std::set<Pattern> patterns;
        for (size_t y = 0; y + 2 < sample.height; ++y) {
            for (size_t x = 0; x + 2 < sample.width; ++x) {
                patterns.insert(pattern(source, sample.width, x, y));
            }
        }
        for (size_t y = 0; y + 2 < region.height; ++y) {
            for (size_t x = 0; x + 2 < region.width; ++x) {
                if (x % 8 >= 6 || y % 8 >= 6) {
                    continue; // bounded nearest-overlap fallback at seams
                }
                require(patterns.contains(pattern(grid.grounds, region.width, x, y)), "unseen 3 x 3 pattern inside a patch");
            }
        }
    }

    void repair()
    {
        LevelPlan plan {{0, 0, 7, 9, 3}, {{7, std::vector<uint8_t>(27, 1)}}};
        std::vector<uint8_t> mask(27);
        for (size_t row = 0; row < 3; ++row) {
            mask[row * 9 + 3] = 1;
            mask[row * 9 + 7] = 2;
        }
        const auto reach = levelReachabilityOf(plan, {}, mask).value();
        const auto report = repairExampleReach(plan, reach, mask).value();
        require(report.repairs == 1 && report.removedDecor == 1 && !report.unrepaired, "decor did not reconnect land");
        require(mask[7] == 2 && mask[16] == 2 && mask[25] == 2, "permanent obstacles were removed");
    }
} // namespace

int main()
try {
    const auto sample = fixture();
    format(sample);
    synthesis(sample);
    repair();
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
