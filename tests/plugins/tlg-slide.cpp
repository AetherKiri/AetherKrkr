#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include "tvpgl.h"

#include <algorithm>
#include <array>

TEST_CASE("TLG slide matches can repeat bytes emitted by the same match",
          "[tlg][slide]") {
    std::array<tjs_uint8, 4096> window{};
    // One literal and a 15-byte copy starting at that literal.
    const tjs_uint8 encoded[] = {0x02, 0x7c, 0x00, 0xc0};
    std::array<tjs_uint8, 16> out{};
    const auto pos = TVPTLG5DecompressSlide_c(
        out.data(), encoded, sizeof(encoded), window.data(), 0);
    REQUIRE(pos == 16);
    CHECK(std::all_of(out.begin(), out.end(), [](auto b) { return b == 0x7c; }));
    CHECK(std::equal(out.begin(), out.end(), window.begin()));
}

TEST_CASE("TLG slide carries repeating patterns across planes and ring wrap",
          "[tlg][slide]") {
    std::array<tjs_uint8, 4096> window{};
    // Contiguous, wrapping in the match, and wrapping in the seed.
    const int start = GENERATE(13, 4084, 4094);
    const tjs_uint8 seed[] = {0, 9, 23, 45};
    tjs_uint8 previous[3]{};
    const auto pos = TVPTLG5DecompressSlide_c(
        previous, seed, sizeof(seed), window.data(), start);
    REQUIRE(pos == ((start + 3) & 4095));
    // A length-extended match of 18 + 7 bytes, ending partway through a repeat.
    const tjs_uint8 encoded[] = {1, static_cast<tjs_uint8>(start & 255),
                                 static_cast<tjs_uint8>(0xf0 | (start >> 8)), 7};
    std::array<tjs_uint8, 25> out{};
    const auto end = TVPTLG5DecompressSlide_c(
        out.data(), encoded, sizeof(encoded), window.data(), pos);
    REQUIRE(end == ((pos + 25) & 4095));
    for(std::size_t i = 0; i < out.size(); ++i) {
        REQUIRE(out[i] == seed[1 + i % 3]);
        REQUIRE(window[(pos + i) & 4095] == out[i]);
    }
}
