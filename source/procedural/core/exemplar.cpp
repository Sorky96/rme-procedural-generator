// SPDX-License-Identifier: GPL-3.0-or-later
#include "procedural/core/exemplar.h"

#include <algorithm>
#include <charconv>
#include <limits>
#include <map>
#include <tuple>

namespace rme::procedural {
    namespace {
        constexpr uint32_t patchSide = 8;
        constexpr uint32_t overlap = 2;
        constexpr uint32_t trials = 8;

        bool validDimensions(uint16_t width, uint16_t height)
        {
            return width && height && width <= exemplarSide && height <= exemplarAtlasHeight && size_t(width) * height <= maxExemplarCells;
        }

        uint64_t mix(uint64_t value)
        {
            value = (value ^ (value >> 30)) * 0xbf58476d1ce4e5b9ULL;
            value = (value ^ (value >> 27)) * 0x94d049bb133111ebULL;
            return value ^ (value >> 31);
        }

        uint64_t at(uint64_t seed, uint32_t x, uint32_t y, uint32_t z)
        {
            return mix(seed ^ mix((uint64_t(y) << 32) | x) ^ mix(z + 0x9e3779b97f4a7c15ULL));
        }

        // The eight-neighbour context counts similar ground. Sorting by it lets us keep the sample's
        // frequencies while preferentially assigning interior stacks to interiors and edge stacks to edges.
        struct DecorCell {
            uint16_t ground;
            uint8_t neighbours;
            uint32_t index;
            uint64_t order;
        };

        std::vector<DecorCell> decorOrder(
            std::span<const uint16_t> grounds, uint32_t width, uint32_t height, const GenerationRegion& region, uint64_t seed,
            std::stop_token stop
        )
        {
            std::vector<DecorCell> cells;
            cells.reserve(grounds.size());
            for (uint32_t y = 0; y < height && !stop.stop_requested(); ++y) {
                for (uint32_t x = 0; x < width; ++x) {
                    const uint32_t index = y * width + x;
                    const uint16_t ground = grounds[index];
                    if (!ground) {
                        continue;
                    }
                    uint8_t similar = 0;
                    for (int dy = -1; dy <= 1; ++dy) {
                        for (int dx = -1; dx <= 1; ++dx) {
                            const int nx = int(x) + dx, ny = int(y) + dy;
                            if ((dx || dy) && nx >= 0 && ny >= 0 && nx < int(width) && ny < int(height)) {
                                similar += grounds[size_t(ny) * width + size_t(nx)] == ground;
                            }
                        }
                    }
                    cells.push_back({ground, similar, index, at(seed, uint32_t(region.x) + x, uint32_t(region.y) + y, uint32_t(region.z))});
                }
            }
            if (!stop.stop_requested()) {
                std::ranges::sort(cells, [](const DecorCell& a, const DecorCell& b) {
                    return std::tie(a.ground, a.neighbours, a.order, a.index) < std::tie(b.ground, b.neighbours, b.order, b.index);
                });
            }
            return cells;
        }
    } // namespace

    bool validExemplar(const Exemplar& sample)
    {
        if (!validDimensions(sample.width, sample.height) || sample.cells.size() != size_t(sample.width) * sample.height
            || sample.grounds.empty() || sample.grounds.size() > maxExemplarEntries || sample.labels.empty()
            || sample.labels.size() > maxExemplarEntries) {
            return false;
        }
        size_t bytes = 8 + 2 * sample.cells.size();
        for (const auto& ground : sample.grounds) {
            if (!ground.item || ground.name.empty() || ground.name.size() > 256 || ground.name.find('\0') != std::string::npos
                || (!ground.brush && !ground.name.starts_with("item ")) || (ground.naturalClass > 4 && ground.naturalClass != 255)) {
                return false;
            }
            bytes += 6 + ground.name.size();
        }
        for (const auto& label : sample.labels) {
            if (!label.ground || label.ground > sample.grounds.size()) {
                return false;
            }
            const auto end = std::ranges::find(label.items, 0);
            if (std::ranges::any_of(std::ranges::subrange(end, label.items.end()), [](uint16_t id) { return id != 0; })) {
                return false;
            }
            bytes += 3 + 2 * size_t(end - label.items.begin());
        }
        return bytes <= maxStyleProfileBytes / 2 && std::ranges::any_of(sample.cells, [](uint16_t id) { return id != 0; })
            && std::ranges::all_of(sample.cells, [&](uint16_t id) { return id <= sample.labels.size(); });
    }

    // Binary little-endian records, encoded as lowercase hex for the tab-delimited profile.
    std::string encodeExemplar(const Exemplar& sample)
    {
        std::string out;
        const auto byte = [&](uint8_t v) {
            constexpr std::string_view hex = "0123456789abcdef";
            out += hex[v >> 4];
            out += hex[v & 15];
        };
        const auto word = [&](uint16_t v) {
            byte(uint8_t(v));
            byte(uint8_t(v >> 8));
        };
        word(sample.width);
        word(sample.height);
        word(uint16_t(sample.grounds.size()));
        word(uint16_t(sample.labels.size()));
        for (const auto& ground : sample.grounds) {
            word(ground.item);
            byte(ground.brush);
            byte(ground.naturalClass);
            word(uint16_t(ground.name.size()));
            for (const unsigned char ch : ground.name) {
                byte(ch);
            }
        }
        for (const auto& label : sample.labels) {
            word(label.ground);
            const auto count = size_t(std::ranges::find(label.items, 0) - label.items.begin());
            byte(uint8_t(count));
            for (const auto id : std::span(label.items).first(count)) {
                word(id);
            }
        }
        for (const auto cell : sample.cells) {
            word(cell);
        }
        return out;
    }

    std::optional<Exemplar> decodeExemplar(std::string_view text)
    {
        if (text.size() > maxStyleProfileBytes || text.size() % 2) {
            return std::nullopt;
        }
        bool good = true;
        const auto byte = [&]() -> uint8_t {
            if (text.size() < 2) {
                good = false;
                return 0;
            }
            unsigned value = 0;
            const auto [ptr, error] = std::from_chars(text.data(), text.data() + 2, value, 16);
            good &= error == std::errc {} && ptr == text.data() + 2;
            text.remove_prefix(2);
            return uint8_t(value);
        };
        const auto word = [&]() -> uint16_t {
            const auto low = byte();
            return uint16_t(low | (uint16_t(byte()) << 8));
        };
        Exemplar sample;
        sample.width = word();
        sample.height = word();
        const auto grounds = word();
        const auto labels = word();
        if (!good || !validDimensions(sample.width, sample.height)) {
            return std::nullopt;
        }
        const size_t cells = size_t(sample.width) * sample.height;
        if (text.size() < 14 * size_t(grounds) + 6 * size_t(labels) + 4 * cells) {
            return std::nullopt;
        }
        sample.grounds.resize(grounds);
        sample.labels.resize(labels);
        sample.cells.resize(cells);
        for (auto& ground : sample.grounds) {
            ground.item = word();
            const auto brush = byte();
            ground.brush = brush == 1;
            ground.naturalClass = byte();
            const auto size = word();
            if (!good || brush > 1 || size > 256 || text.size() < 2 * size_t(size)) {
                return std::nullopt;
            }
            for (uint16_t i = 0; i < size; ++i) {
                ground.name += char(byte());
            }
        }
        for (auto& label : sample.labels) {
            label.ground = word();
            const auto count = byte();
            if (!good || count > label.items.size()) {
                return std::nullopt;
            }
            for (auto& id : std::span(label.items).first(count)) {
                id = word();
                if (!id) {
                    return std::nullopt;
                }
            }
        }
        if (text.size() != 4 * cells) {
            return std::nullopt;
        }
        for (auto& cell : sample.cells) {
            cell = word();
        }
        if (!good || !validExemplar(sample)) {
            return std::nullopt;
        }
        return sample;
    }

    std::expected<Exemplar, std::string> mergeExemplars(std::span<const Exemplar* const> samples)
    {
        Exemplar atlas;
        size_t height = 0;
        for (const auto* sample : samples) {
            if (!sample || !validExemplar(*sample)) {
                return std::unexpected("A sample has no usable exemplar.");
            }
            atlas.width = std::max(atlas.width, sample->width);
            height += sample->height + 2;
        }
        if (!height || height - 2 > exemplarAtlasHeight || !validDimensions(atlas.width, uint16_t(height - 2))) {
            return std::unexpected("The combined exemplar exceeds the cell limit. Use smaller sample rectangles.");
        }
        atlas.height = uint16_t(height - 2);
        atlas.cells.resize(size_t(atlas.width) * atlas.height);
        std::map<std::tuple<std::string_view, bool, uint16_t>, uint16_t> grounds;
        std::map<std::pair<uint16_t, ExemplarStack>, uint16_t> labels;
        size_t row = 0;
        for (const auto* sample : samples) {
            std::vector<uint16_t> groundIds;
            for (const auto& ground : sample->grounds) {
                const auto [entry, added] = grounds.try_emplace({ground.name, ground.brush, ground.brush ? uint16_t(0) : ground.item});
                if (added) {
                    if (atlas.grounds.size() == maxExemplarEntries) {
                        return std::unexpected("Too many exemplar grounds.");
                    }
                    atlas.grounds.push_back(ground);
                    entry->second = uint16_t(atlas.grounds.size());
                }
                groundIds.push_back(entry->second);
            }
            std::vector<uint16_t> labelIds {0};
            for (const auto& label : sample->labels) {
                const uint16_t ground = groundIds[label.ground - 1];
                const auto [entry, added] = labels.try_emplace({ground, label.items});
                if (added) {
                    if (atlas.labels.size() == maxExemplarEntries) {
                        return std::unexpected("Too many exemplar labels.");
                    }
                    atlas.labels.push_back({ground, label.items});
                    entry->second = uint16_t(atlas.labels.size());
                }
                labelIds.push_back(entry->second);
            }
            for (size_t y = 0; y < sample->height; ++y) {
                for (size_t x = 0; x < sample->width; ++x) {
                    atlas.cells[(row + y) * atlas.width + x] = labelIds[sample->cells[y * sample->width + x]];
                }
            }
            row += sample->height + 2;
        }
        return atlas;
    }

    std::expected<ExampleGrid, ExampleError> synthesizeExample(
        const Exemplar& sample, const GenerationRegion& region, uint64_t seed, std::span<const uint8_t> mask,
        std::span<const uint8_t> protection, std::stop_token stop
    )
    try {
        const uint64_t count = uint64_t(region.width) * region.height;
        if (stop.stop_requested()) {
            return std::unexpected(ExampleError::Cancelled);
        }
        if (!validExemplar(sample) || !region.width || !region.height || count > 4'000'000 || region.x < 0 || region.y < 0 || region.z < 0
            || (!mask.empty() && mask.size() != count) || (!protection.empty() && protection.size() != count)) {
            return std::unexpected(ExampleError::InvalidInput);
        }
        std::vector<uint16_t> source(sample.cells.size());
        std::vector<uint32_t> occupied;
        occupied.reserve(source.size());
        std::vector<uint64_t> sampleCounts(sample.grounds.size() + 1), placedCounts(sampleCounts.size());
        for (size_t i = 0; i < source.size(); ++i) {
            if (!sample.cells[i]) {
                continue;
            }
            source[i] = sample.labels[sample.cells[i] - 1].ground;
            occupied.push_back(uint32_t(i));
            ++sampleCounts[source[i]];
        }
        const uint32_t sw = sample.width, sh = sample.height;
        auto nearest = source;
        auto frontier = occupied;
        frontier.reserve(source.size());
        for (size_t head = 0; head < frontier.size(); ++head) {
            if (head % 4096 == 0 && stop.stop_requested()) {
                return std::unexpected(ExampleError::Cancelled);
            }
            const uint32_t i = frontier[head], x = i % sw, y = i / sw;
            for (const auto next : {y ? i - sw : i, x + 1 < sw ? i + 1 : i, y + 1 < sh ? i + sw : i, x ? i - 1 : i}) {
                if (nearest[next]) {
                    continue;
                }
                nearest[next] = nearest[i];
                frontier.push_back(next);
            }
        }

        // Quilt small overlapping patches. A finite candidate search is also the contradiction
        // budget: with no exact overlap, use the candidate with the fewest disagreements.
        ExampleGrid result {std::vector<uint16_t>(size_t(count)), std::vector<uint16_t>(size_t(count))};
        const uint32_t x0 = uint32_t(region.x), y0 = uint32_t(region.y), z = uint32_t(region.z);
        const uint32_t xEnd = x0 + region.width, yEnd = y0 + region.height;
        const auto writable = [&](size_t i) { return (mask.empty() || mask[i]) && (protection.empty() || !protection[i]); };
        const auto originOf = [](uint32_t anchor, uint32_t width) {
            return width < patchSide ? anchor : std::min(anchor - std::min(anchor, patchSide / 2), width - patchSide);
        };
        uint64_t placed = 0;
        std::vector<uint8_t> patchCounts(sampleCounts.size());
        for (uint32_t by = y0 / patchSide * patchSide; by < yEnd; by += patchSide) {
            if (stop.stop_requested()) {
                return std::unexpected(ExampleError::Cancelled);
            }
            for (uint32_t bx = x0 / patchSide * patchSide; bx < xEnd; bx += patchSide) {
                const uint32_t left = std::max(x0, bx), top = std::max(y0, by);
                const uint32_t right = std::min(xEnd, bx + patchSide), bottom = std::min(yEnd, by + patchSide);
                const auto targetIndex = [&](uint32_t x, uint32_t y) { return size_t(y - y0) * region.width + x - x0; };
                const auto sourceIndex = [&](uint32_t origin, uint32_t x, uint32_t y) {
                    return size_t((origin / sw + (y + sh - by % sh) % sh) % sh) * sw + (origin % sw + (x + sw - bx % sw) % sw) % sw;
                };
                uint64_t patchCells = 0;
                for (uint32_t y = top; y < bottom; ++y) {
                    for (uint32_t x = left; x < right; ++x) {
                        patchCells += writable(targetIndex(x, y));
                    }
                }
                if (!patchCells) {
                    continue;
                }
                const uint64_t random = at(seed, bx, by, z);
                uint32_t best = 0, bestScore = UINT32_MAX;
                for (uint32_t k = 0; k < trials; ++k) {
                    const auto anchor = occupied[mix(random + k) % occupied.size()];
                    const auto origin = originOf(anchor / sw, sh) * sw + originOf(anchor % sw, sw);
                    uint32_t score = 0;
                    for (uint32_t y = top - std::min(top - y0, overlap); y < bottom; ++y) {
                        const uint32_t limit = y < top ? right : left;
                        for (uint32_t x = left - std::min(left - x0, overlap); x < limit; ++x) {
                            const auto previous = result.grounds[targetIndex(x, y)];
                            score += 4 * (previous && previous != source[sourceIndex(origin, x, y)]);
                        }
                    }
                    // Prefer recorded ground to hole fill and softly penalize overshooting its sample share.
                    std::array<uint16_t, patchSide * patchSide> touched {};
                    size_t touchedCount = 0;
                    for (uint32_t y = top; y < bottom; ++y) {
                        for (uint32_t x = left; x < right; ++x) {
                            if (!writable(targetIndex(x, y))) {
                                continue;
                            }
                            const auto i = sourceIndex(origin, x, y);
                            const auto ground = nearest[i];
                            if (!patchCounts[ground]) {
                                touched[touchedCount++] = ground;
                            }
                            const uint64_t target = sampleCounts[ground] * (placed + patchCells) / occupied.size();
                            score += !source[i];
                            score += placedCounts[ground] + ++patchCounts[ground] > target;
                        }
                    }
                    for (const auto ground : std::span(touched).first(touchedCount)) {
                        patchCounts[ground] = 0;
                    }
                    if (score < bestScore) {
                        best = origin;
                        bestScore = score;
                    }
                }
                for (uint32_t y = top; y < bottom; ++y) {
                    for (uint32_t x = left; x < right; ++x) {
                        const auto i = targetIndex(x, y);
                        if (!writable(i)) {
                            continue;
                        }
                        result.grounds[i] = nearest[sourceIndex(best, x, y)];
                        ++placedCounts[result.grounds[i]];
                    }
                }
                placed += patchCells;
            }
        }

        const auto from = decorOrder(source, sw, sh, {}, seed ^ 0x86bd128cULL, stop);
        const auto to = decorOrder(result.grounds, region.width, region.height, region, seed ^ 0xa608f155ULL, stop);
        size_t first = 0, target = 0;
        while (target < to.size() && !stop.stop_requested()) {
            const auto ground = to[target].ground;
            while (from[first].ground < ground) {
                ++first;
            }
            size_t end = first + 1, targetEnd = target + 1;
            while (end < from.size() && from[end].ground == ground) {
                ++end;
            }
            while (targetEnd < to.size() && to[targetEnd].ground == ground) {
                ++targetEnd;
            }
            const uint64_t n = targetEnd - target, m = end - first;
            const auto phase = at(seed ^ ground, x0, y0, z) % m;
            for (uint64_t j = 0; j < n; ++j) {
                result.labels[to[target + j].index] = sample.cells[from[first + (j * m + phase) / n].index];
            }
            first = end;
            target = targetEnd;
        }
        if (stop.stop_requested()) {
            return std::unexpected(ExampleError::Cancelled);
        }
        return result;
    } catch (const std::bad_alloc&) {
        return std::unexpected(ExampleError::AllocationFailed);
    }

    std::vector<uint8_t> exampleClasses(const Exemplar& sample, std::span<const uint16_t> grounds)
    {
        std::vector<uint8_t> classes;
        classes.reserve(grounds.size());
        for (const auto ground : grounds) {
            classes.push_back(ground ? sample.grounds[ground - 1].naturalClass : 255);
        }
        return classes;
    }

    uint64_t exampleWorkingBytes(const Exemplar& sample, uint64_t cells)
    {
        return 64 * (cells + sample.cells.size()) + 65536;
    }
} // namespace rme::procedural
