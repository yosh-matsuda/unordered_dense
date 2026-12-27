#include <ankerl/unordered_dense.h>

#include <app/doctest.h>

#include <cstddef>
#include <cstdint>
#include <forward_list>
#include <random>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

// A table of a few values has no index, only the fingerprints of its values, and it gets one when it
// outgrows them. Everything a table does has to give the same answer on both sides of that line.

namespace {

constexpr auto max_unindexed = std::size_t{8};

template <typename Map, typename Ref>
void require_same(Map const& map, Ref const& ref, std::uint64_t num_keys) {
    REQUIRE(map.size() == ref.size());
    for (std::uint64_t k = 0; k < num_keys; ++k) {
        auto const it = map.find(k);
        auto const expected = ref.find(k);
        REQUIRE((it != map.end()) == (expected != ref.end()));
        if (expected != ref.end()) {
            REQUIRE(it->second == expected->second);
        }
    }
}

// Every key has the same fingerprint, so only the comparison tells them apart.
struct same_fingerprint_hash {
    using is_avalanching = void;
    auto operator()(std::uint64_t x) const noexcept -> std::uint64_t {
        return x << 32U;
    }
};

} // namespace

TEST_CASE_MAP("unindexed_agrees_with_std_unordered_map", std::uint64_t, std::uint64_t) {
    auto rng = std::mt19937_64(123); // NOLINT(bugprone-random-generator-seed)
    constexpr auto num_keys = std::uint64_t{14};
    for (std::size_t round = 0; round < 100; ++round) {
        auto map = map_t();
        auto ref = std::unordered_map<std::uint64_t, std::uint64_t>();
        for (std::uint64_t i = 0; i < 200; ++i) {
            auto const k = rng() % num_keys;
            switch (rng() % 12) {
            case 0:
            case 1:
                REQUIRE(map.try_emplace(k, i).second == ref.try_emplace(k, i).second);
                break;
            case 2:
                REQUIRE(map.emplace(k, i).second == ref.emplace(k, i).second);
                break;
            case 3:
                map[k] = i;
                ref[k] = i;
                break;
            case 4:
            case 5:
            case 6:
                REQUIRE(map.erase(k) == ref.erase(k));
                break;
            case 7:
                if (!map.empty()) {
                    auto const it = map.begin() + static_cast<std::ptrdiff_t>(rng() % map.size());
                    ref.erase(it->first);
                    map.erase(it);
                }
                break;
            case 8: {
                auto copy = map;
                require_same(copy, ref, num_keys);
                map = std::move(copy);
                break;
            }
            case 9: {
                auto other = map_t();
                other[k] = i;
                map.merge(other);
                ref.try_emplace(k, i);
                break;
            }
            case 10:
                if (rng() % 8 == 0) {
                    map.clear();
                    ref.clear();
                }
                break;
            default: {
                auto const range = std::vector<std::pair<std::uint64_t, std::uint64_t>>{{k, i}, {(k + 1) % num_keys, i}};
                map.insert(range.begin(), range.end());
                ref.insert(range.begin(), range.end());
                break;
            }
            }
            require_same(map, ref, num_keys);
        }
    }
}

TEST_CASE_MAP("the_index_appears_with_the_value_that_does_not_fit", std::uint64_t, std::uint64_t) {
    auto map = map_t();
    map.reserve(max_unindexed);
    for (std::uint64_t i = 0; i < max_unindexed; ++i) {
        map[i] = i;
        REQUIRE(map.bucket_count() == 0);
    }
    REQUIRE_FALSE(map.try_emplace(0, 1).second); // a duplicate does not need the room
    REQUIRE(map.bucket_count() == 0);
    map.max_load_factor(0.5F); // must not touch the fingerprints
    REQUIRE(map.contains(max_unindexed - 1));
    map[max_unindexed] = max_unindexed;
    REQUIRE(map.bucket_count() == 32);
    for (std::uint64_t i = 0; i <= max_unindexed; ++i) {
        REQUIRE(map.at(i) == i);
    }
}

TEST_CASE("unindexed_compares_keys_of_equal_fingerprint") {
    auto map = ankerl::unordered_dense::map<std::uint64_t, int, same_fingerprint_hash>();
    for (int i = 0; i < static_cast<int>(max_unindexed); ++i) {
        REQUIRE(map.try_emplace(static_cast<std::uint64_t>(i), i).second);
    }
    REQUIRE(map.bucket_count() == 0);
    REQUIRE_FALSE(map.contains(100));
    REQUIRE(map.erase(1) == 1);
    for (int i = 0; i < static_cast<int>(max_unindexed); ++i) {
        REQUIRE(map.contains(static_cast<std::uint64_t>(i)) == (i != 1));
    }
}

TEST_CASE("unindexed_visit_replace_key_and_view") {
    using map_t = ankerl::unordered_dense::map<std::string, int>;
    auto map = map_t{{"a", 1}, {"b", 2}, {"c", 3}};
    REQUIRE(map.bucket_count() == 0);

    auto const keys = std::vector<std::string>{"c", "x", "a"};
    auto sum = 0;
    REQUIRE(map.visit(keys.begin(), keys.end(), [&](auto& kv) {
        sum += kv.second;
    }) == 2);
    REQUIRE(sum == 4);

    REQUIRE(map.replace_key(map.find("b"), "d").second);
    REQUIRE_FALSE(map.contains("b"));
    REQUIRE(map.at("d") == 2);

    using int_map_t = ankerl::unordered_dense::map<std::uint64_t, std::uint64_t>;
    auto const source = int_map_t{{1, 10}, {2, 20}};
    auto values = source.values();
    auto const loaded = int_map_t(std::move(values), source.index(), ankerl::unordered_dense::trust::checked);
    REQUIRE(loaded == source);
}

TEST_CASE_MAP("leaving_the_unindexed_state_respects_max_load_factor", std::uint64_t, std::uint64_t) {
    for (auto const ml : {0.1F, 0.2F}) {
        auto map = map_t();
        map.max_load_factor(ml);
        for (std::uint64_t i = 0; i < max_unindexed; ++i) {
            map[i] = i;
        }
        auto replaced = map;
        REQUIRE(replaced.replace_key(replaced.begin(), 100).second);
        REQUIRE(replaced.load_factor() <= ml);
        map[max_unindexed] = max_unindexed;
        REQUIRE(map.load_factor() <= ml);
        for (std::uint64_t i = 0; i <= max_unindexed; ++i) {
            REQUIRE(map.contains(i));
        }
    }
}

namespace {

struct armed_hash {
    using is_avalanching = void;
    static inline bool armed = false; // NOLINT(cppcoreguidelines-avoid-non-const-global-variables)
    auto operator()(std::uint64_t x) const -> std::uint64_t {
        if (armed) {
            throw std::runtime_error("hash");
        }
        return ankerl::unordered_dense::hash<std::uint64_t>{}(x);
    }
};

} // namespace

TEST_CASE("view_of_an_unindexed_table_calls_no_hash") {
    using map_t = ankerl::unordered_dense::map<std::uint64_t, int, armed_hash>;
    auto map = map_t{{1, 10}, {2, 20}};
    armed_hash::armed = true;
    auto const view = map.view();
    auto const owned = map_t(view);
    armed_hash::armed = false;
    REQUIRE(view.at(2) == 20);
    REQUIRE(owned == map);
}

TEST_CASE("an_unindexed_view_rejects_values_that_are_not_there") {
    using view_t = ankerl::unordered_dense::map_view<std::uint64_t, std::uint64_t>;
    REQUIRE_THROWS_AS(view_t({nullptr, 1}, {}, ankerl::unordered_dense::trust::checked), std::invalid_argument);
}

TEST_CASE("a_range_insert_looks_at_no_more_than_fits") {
    auto const few = std::forward_list<std::pair<std::uint64_t, int>>{{1, 1}, {2, 2}, {1, 3}};
    auto map = ankerl::unordered_dense::map<std::uint64_t, int>();
    map.insert(few.begin(), few.end());
    REQUIRE(map.size() == 2);
    REQUIRE(map.bucket_count() == 0);
    auto many = std::forward_list<std::pair<std::uint64_t, int>>();
    for (int i = 0; i < 100; ++i) {
        many.emplace_front(static_cast<std::uint64_t>(i), i);
    }
    map.insert(many.begin(), many.end());
    REQUIRE(map.size() == 100);
    REQUIRE(map.at(1) == 1);
}
