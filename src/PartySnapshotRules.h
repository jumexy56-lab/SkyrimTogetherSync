#pragma once
#include <chrono>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>
#include <utility>

namespace TS::PartySnapshotRules {
    inline constexpr auto reportRetention = std::chrono::minutes(10);
    inline constexpr auto applyFreshness = std::chrono::milliseconds(6500);
    inline constexpr auto changeDelay = std::chrono::milliseconds(1500);
    inline bool RetainForReport(std::chrono::steady_clock::duration age) {
        return age >= std::chrono::steady_clock::duration::zero() && age <= reportRetention;
    }
    inline bool IsFresh(std::chrono::steady_clock::duration age) {
        return age >= std::chrono::steady_clock::duration::zero() && age <= applyFreshness;
    }
    inline bool CanApply(std::chrono::steady_clock::duration age, std::chrono::steady_clock::duration unchanged) {
        return IsFresh(age) && unchanged >= changeDelay;
    }
    constexpr unsigned maxChunks=96;
    constexpr unsigned maxBody=12000;
    struct Assembly {
        std::uint64_t serial{},lastComplete{};
        std::vector<std::optional<std::string>> chunks;
        // A complete, immutable snapshot is delivered only once. Missing or
        // conflicting chunks never replace an older complete journal.
        std::optional<std::vector<std::string>> Accept(std::uint64_t id,unsigned index,unsigned total,std::string_view body) {
            if (!id || id<=lastComplete || id<serial || !total || total>maxChunks || index>=total || body.size()>maxBody)
                return std::nullopt;
            if (id>serial) { serial=id; chunks.assign(total,std::nullopt); }
            if (chunks.size()!=total) return std::nullopt;
            auto& slot=chunks[index];
            if (slot && *slot!=body) { lastComplete=id; chunks.clear(); return std::nullopt; }
            slot=std::string(body);
            for (const auto& c:chunks) if (!c) return std::nullopt;
            std::vector<std::string> complete;
            complete.reserve(total);
            for(auto& c:chunks) complete.push_back(std::move(*c));
            lastComplete=id;
            chunks.clear();
            return complete;
        }
    };
}
