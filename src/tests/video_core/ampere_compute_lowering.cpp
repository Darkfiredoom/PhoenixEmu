// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>

#include "shader_recompiler/frontend/ampere/lower_to_maxwell.h"

namespace {
using Shader::Ampere::Instruction;
using Shader::Ampere::LowerToMaxwell;

constexpr Instruction Exit{{0x0000794d, 0, 0x03800000, 0}};

TEST_CASE("Ampere Ocarina high effective address negates the register base",
          "[video_core][ampere]") {
    const Instruction capture{{0x01017211, 0x80000000, 0x078ff0ff, 0x000fca00}};
    for (const u32 guard : {1U, 7U, 9U}) {
        auto instruction = capture;
        instruction.words[0] = (instruction.words[0] & ~0xf000U) | (guard << 12);
        const auto lowered = LowerToMaxwell(std::array{instruction, Exit});
        INFO(lowered.error);
        REQUIRE(lowered);
        REQUIRE(lowered.instructions.size() == 3);
        CHECK(lowered.instructions[0] == (0x38280000002001faULL | (u64{guard} << 16)));
        CHECK(lowered.instructions[1] == (0x5c1100000000fa01ULL | (u64{guard} << 16)));
    }
    for (const u32 bit : {62U, 74U, 81U}) {
        auto invalid = capture;
        invalid.words[bit / 32] ^= 1U << (bit % 32);
        CHECK_FALSE(LowerToMaxwell(std::array{invalid, Exit}));
    }
}

TEST_CASE("Ampere surface reductions lower to SUATOM with every supported operation",
          "[video_core][ampere]") {
    for (u32 op = 0; op < 8; ++op) {
        for (const u32 dimension : {0U, 1U, 2U, 3U, 4U, 5U}) {
            for (const u32 guard : {1U, 7U, 9U}) {
                const Instruction instruction{{0x0400059fU | (guard << 12),
                    0x00008400U | (dimension << 29), 0x0010e000U | (op << 23), 0}};
                const auto lowered = LowerToMaxwell(std::array{instruction, Exit});
                if (op == 3 || op == 4) {
                    REQUIRE_FALSE(lowered);
                    continue;
                }
                INFO(lowered.error);
                REQUIRE(lowered);
                REQUIRE(lowered.required_texture_buffer == 0);
                CHECK(lowered.instructions[0] == (0xea000000000004ffULL | (u64{guard} << 16) |
                    (u64{op} << 29) | (u64{dimension} << 33) | (0x84ULL << 36)));
                auto signed_type = instruction;
                signed_type.words[2] |= 1U << 9;
                const auto signed_lowered = LowerToMaxwell(std::array{signed_type, Exit});
                INFO(signed_lowered.error);
                // The PTX ISA gives .s32 only to ADD, MIN and MAX.
                if (op > 2) {
                    REQUIRE_FALSE(signed_lowered);
                } else {
                    REQUIRE(signed_lowered);
                    CHECK(signed_lowered.instructions[0] == (0xea000000000004ffULL |
                        (u64{guard} << 16) | (u64{op} << 29) | (u64{dimension} << 33) |
                        (0x84ULL << 36) | (1ULL << 51)));
                }
                auto invalid = instruction;
                invalid.words[2] |= 2U << 9;
                CHECK_FALSE(LowerToMaxwell(std::array{invalid, Exit}));
            }
        }
    }
}

TEST_CASE("Ampere LEA.HI with a constant base and no carry lowers", "[video_core][ampere]") {
    // LEA.HI R1, R17, c[0][0x0], RZ, 0x1e from Pokemon Pokopia's compute shaders.
    const std::array<Instruction, 2> code{{{{0x11017a11, 0x00c00000, 0x078ff0ff, 0x000fe400}}, Exit}};
    const auto lowered = LowerToMaxwell(code);
    INFO(lowered.error);
    REQUIRE(static_cast<bool>(lowered));
    const auto& out = lowered.instructions;
    // R250 = R17 >> 2 (32 - 0x1e, unsigned), then R1 = R250 + the constant.
    REQUIRE(std::find(out.begin(), out.end(), 0x38280000002711faULL) != out.end());
    REQUIRE(std::find(out.begin(), out.end(), 0x5c1000000fb7fa01ULL) != out.end());
}

TEST_CASE("Ampere LEA.HI with a constant base still rejects a carry out", "[video_core][ampere]") {
    // The same LEA.HI writing a carry out to P0 has no lowering yet.
    Instruction carry{{0x11017a11, 0x00c00000, 0x078ff0ff, 0x000fe400}};
    carry.words[2] &= ~(7U << 17);
    const std::array<Instruction, 2> code{{carry, Exit}};
    REQUIRE_FALSE(static_cast<bool>(LowerToMaxwell(code)));
}

TEST_CASE("Ampere LEA with a constant base and no carry out lowers to ISCADD", "[video_core][ampere]") {
    // LEA R0, R0, c[0][0x2e0]-style constant, 0x8 from Pokemon Pokopia's album compute shaders.
    const std::array<Instruction, 2> code{{{{0x00007a11, 0x01002e00, 0x078e40ff, 0x000fe200}}, Exit}};
    const auto lowered = LowerToMaxwell(code);
    INFO(lowered.error);
    REQUIRE(static_cast<bool>(lowered));
    // ISCADD R0, R0, R251, 8 with the constant loaded into R251, and no carry compare.
    const auto& out = lowered.instructions;
    REQUIRE(std::find(out.begin(), out.end(), 0x5c1804000fb70000ULL) != out.end());
    REQUIRE(std::none_of(out.begin(), out.end(), [](u64 i) { return (i >> 48) == 0x5b60; }));
}

TEST_CASE("Ampere SHF.L.U32.HI immediate without .W lowers to a clamping SHL", "[video_core][ampere]") {
    // SHF.L.U32.HI R16, RZ, R14, 0xff from Pokemon Pokopia's photo compute shaders.
    const std::array<Instruction, 2> code{{{{0xff107419, 0x000000ff, 0x0001060e, 0x080fe400}}, Exit}};
    const auto lowered = LowerToMaxwell(code);
    INFO(lowered.error);
    REQUIRE(static_cast<bool>(lowered));
    // SHL R16, R250, R14 without .W (bit 39), so a shift of 32 or more gives zero.
    const auto& out = lowered.instructions;
    REQUIRE(std::find(out.begin(), out.end(), 0x5c48000000e7fa10ULL) != out.end());
}

TEST_CASE("Ampere SHF.L.U32.HI shifts a high word from a constant", "[video_core][ampere]") {
    // SHF.L.U32.HI R1, RZ, R6, c[4][0x4] from a Final Fantasy VII Rebirth compute shader.
    const Instruction capture{{0xff017619, 0x01000100, 0x00010606, 0x000fc800}};
    const auto lowered = LowerToMaxwell(std::array{capture, Exit});
    INFO(lowered.error);
    REQUIRE(lowered);
    // R250 = c[4][0x4], then SHL R1, R250, R6 without .W, so a shift of 32 or more gives zero.
    CHECK(lowered.instructions[0] == 0x4c980790001700faULL);
    CHECK(lowered.instructions[1] == 0x5c4800000067fa01ULL);

    auto wrapped = capture;
    wrapped.words[2] |= 1U << 11;
    const auto wrapped_lowered = LowerToMaxwell(std::array{wrapped, Exit});
    REQUIRE(wrapped_lowered);
    CHECK(wrapped_lowered.instructions[1] == 0x5c4800800067fa01ULL);

    // A low word, |c|, -c, another type, a right shift, the low result and a bindless constant.
    for (const u32 bit : {24U, 62U, 63U, 73U, 76U, 80U, 91U}) {
        auto invalid = capture;
        invalid.words[bit / 32] ^= 1U << (bit % 32);
        CHECK_FALSE(LowerToMaxwell(std::array{invalid, Exit}));
    }
}

TEST_CASE("Ampere LEA.HI negates a constant base", "[video_core][ampere]") {
    // LEA.HI R5, R0, -c[4][0x34], RZ, 0x8 from a Final Fantasy VII Rebirth compute shader.
    const Instruction capture{{0x00057a11, 0x81000d00, 0x078f40ff, 0x020fc800}};
    const auto lowered = LowerToMaxwell(std::array{capture, Exit});
    INFO(lowered.error);
    REQUIRE(lowered);
    // R250 = R0 >> 24, then IADD R5, R250, -R251 with the constant in R251.
    const auto& out = lowered.instructions;
    CHECK(std::ranges::count(out, 0x38280000018700faULL) == 1);
    CHECK(std::ranges::count(out, 0x5c1100000fb7fa05ULL) == 1);

    auto positive = capture;
    positive.words[1] &= ~(1U << 31);
    const auto positive_lowered = LowerToMaxwell(std::array{positive, Exit});
    REQUIRE(positive_lowered);
    CHECK(std::ranges::count(positive_lowered.instructions, 0x5c1000000fb7fa05ULL) == 1);

    // |c|, the carry form and a carry out.
    for (const u32 bit : {62U, 74U, 81U}) {
        auto invalid = capture;
        invalid.words[bit / 32] ^= 1U << (bit % 32);
        CHECK_FALSE(LowerToMaxwell(std::array{invalid, Exit}));
    }
}

TEST_CASE("Ampere gathers with the handle in a register take AOFFI offsets",
          "[video_core][ampere]") {
    // TLD4.B.R.AOFFI R8 (R10), R30 (x, y), R32 (handle, offsets), 2D, RGBA from a Final Fantasy
    // VII Rebirth compute shader.
    const Instruction capture{{0x1e087364, 0x38000020, 0x041e1f0a, 0x00014200}};
    const auto move = [](u32 target, u32 source) {
        return 0x5c98078000070000ULL | target | (u64{source} << 20);
    };
    const auto lowered = LowerToMaxwell(std::array{capture, Exit});
    INFO(lowered.error);
    REQUIRE(lowered);
    const std::vector<u64> expected{
        move(250, 30), move(251, 31), move(246, 32), move(247, 33), 0xdefa0017af67fafaULL,
        move(8, 250),  move(9, 251),  move(10, 252), move(11, 253),
    };
    REQUIRE(lowered.instructions.size() == expected.size() + 1);
    CHECK(std::equal(expected.begin(), expected.end(), lowered.instructions.begin()));

    // Without offsets R33 is not read and the gather has none.
    auto plain = capture;
    plain.words[2] &= ~(1U << 12);
    const auto plain_lowered = LowerToMaxwell(std::array{plain, Exit});
    REQUIRE(plain_lowered);
    CHECK(std::ranges::count(plain_lowered.instructions, move(247, 33)) == 0);
    CHECK(std::ranges::count(plain_lowered.instructions, 0xdefa0007af67fafaULL) == 1);

    // Per-tap offsets, a depth compare and F16 results.
    for (const u32 bit : {77U, 78U, 79U}) {
        auto invalid = capture;
        invalid.words[bit / 32] ^= 1U << (bit % 32);
        CHECK_FALSE(LowerToMaxwell(std::array{invalid, Exit}));
    }
}

TEST_CASE("Ampere BMSK clamps both shifts when the destination aliases either input",
          "[video_core][ampere]") {
    struct Mask {
        u32 guard, dest, start, width;
        Instruction instruction;
    };
    for (const auto& [guard, dest, start, width, mask] : {
             // ELDEN RING's light list compute program, then two from Devil May Cry 5.
             Mask{3, 16, 18, 25, {{0x1210321b, 0x19, 0, 0x000fc800}}},
             Mask{7, 52, 7, 52, {{0x0734721b, 0x34, 0, 0x000fc800}}},
             Mask{7, 13, 14, 13, {{0x0e0d721b, 0x0d, 0, 0x000fc800}}},
             Mask{9, 23, 23, 68, {{0x1717921b, 0x44, 0, 0x000fc800}}},
         }) {
        const auto lowered = LowerToMaxwell(std::array{mask, Exit});
        INFO(lowered.error);
        REQUIRE(lowered);
        REQUIRE(lowered.instructions.size() == 5);
        const u64 predicate = u64{guard} << 16;
        CHECK(lowered.instructions[0] == (0x010ffffffff0f0faULL | predicate));
        CHECK(lowered.instructions[1] ==
              (0x5c4800000000fafaULL | predicate | (u64{width} << 20)));
        CHECK(lowered.instructions[2] == (0x044ffffffff0fafaULL | predicate));
        CHECK(lowered.instructions[3] ==
              (0x5c4800000000fa00ULL | predicate | (u64{start} << 20) | dest));
    }
    // Wrap mode (bit 75), an unknown source bit and RZ as the destination.
    for (const auto invalid : {Instruction{{0x1514721b, 20, 0x800, 0}},
                               Instruction{{0x1514721b, 0x114, 0, 0}},
                               Instruction{{0x15ff721b, 20, 0, 0}}}) {
        CHECK_FALSE(LowerToMaxwell(std::array{invalid, Exit}));
    }
}

TEST_CASE("Ampere guarded UIADD3 lowers to a guarded IADD32I or IADD", "[video_core][ampere]") {
    // @!UP0 UIADD3 UR6, UR14, 0x1c, URZ from Pokemon Pokopia's photo compute shaders.
    // @UP0 UIADD3 UR6, UR6, UR7, URZ from the same shaders (UR second source).
    struct Case { u32 guarded, plain, guard; };
    // @!UP1 UIADD3 UR6, UR9, UR8, UR6 (a third source: two guarded adds).
    struct Words { u32 b, w2, w3; };
    const auto words = [](u32 guarded) {
        return guarded == 0x0e068890 ? Words{0x1c, 0x0fffe03f, 0x000fcc00}
             : guarded == 0x06060290 ? Words{0x7, 0x0fffe03f, 0x000fc800}
                                     : Words{0x8, 0x0fffe006, 0x000fc800};
    };
    for (const Case c : {Case{0x0e068890, 0x0e067890, 0xe}, Case{0x06060290, 0x06067290, 0x6},
                         Case{0x09069290, 0x09067290, 0xd}}) {
        const Words w = words(c.guarded);
        const std::array<Instruction, 2> guarded{{{{c.guarded, w.b, w.w2, w.w3}}, Exit}};
        const std::array<Instruction, 2> plain{{{{c.plain, w.b, w.w2, w.w3}}, Exit}};
        const auto lowered = LowerToMaxwell(guarded);
        INFO(lowered.error);
        REQUIRE(static_cast<bool>(lowered));
        const auto reference = LowerToMaxwell(plain);
        REQUIRE(static_cast<bool>(reference));
        // The same add as the unguarded one, predicated on P6 (negated for @!UP0) where UP0 is swapped in.
        // Every add of the unguarded lowering appears again, predicated on the swapped-in guard.
        const auto& out = lowered.instructions;
        for (const u64 add : reference.instructions) {
            if ((add >> 52) == 0xe30) continue; // EXIT
            const u64 guarded_add = (add & ~(u64{0xf} << 16)) | (u64{c.guard} << 16);
            REQUIRE(std::find(out.begin(), out.end(), guarded_add) != out.end());
        }
    }
}

TEST_CASE("Ampere DEPBAR.LE preserves shared visibility for SB0 wait lists", "[video_core][ampere]") {
    // DEPBAR.LE SB5, 0x1 and DEPBAR.LE SB0, 0x0, {3,2,1} (Pokemon Pokopia's photo compute shaders).
    for (const u32 word : {0x0000d040U, 0x0000800eU, 0x00008000U, 0x00008fffU, 0x0000ffffU}) {
        const std::array<Instruction, 2> code{{{{0x0000791a, word, 0, 0x000fce00}}, Exit}};
        const auto lowered = LowerToMaxwell(code);
        INFO(lowered.error);
        REQUIRE(static_cast<bool>(lowered));
        REQUIRE(lowered.instructions.size() == 1);
        REQUIRE(lowered.instructions.back() == 0xe30000000007000fULL);
        const Instruction copy{{0x02067fae, 0, 0x0f901c08, 0}};
        const auto copying = LowerToMaxwell(std::array{copy, code[0], Exit});
        INFO(copying.error);
        REQUIRE(copying);
        const bool shared_wait = (word & 0x7000U) == 0;
        REQUIRE(std::count(copying.instructions.begin(), copying.instructions.end(),
                           0xef98000000070000ULL) == (shared_wait ? 1 : 0));
        REQUIRE(copying.source_instruction_offsets[2] - copying.source_instruction_offsets[1] ==
                (shared_wait ? 1U : 0U));
        if (shared_wait) {
            REQUIRE(copying.instructions[copying.source_instruction_offsets[1]] ==
                    0xef98000000070000ULL);
        }
        REQUIRE(copying.instructions.back() == 0xe30000000007000fULL);
    }
}

TEST_CASE("Ampere guarded USHF.R.U32.HI lowers to a guarded SHR", "[video_core][ampere]") {
    // @UP0 USHF.R.U32.HI UR7, URZ, 0x2, UR6 from Pokemon Pokopia's photo compute shaders.
    const std::array<Instruction, 2> guarded{{{{0x3f070899, 0x2, 0x08011606, 0x000fcc00}}, Exit}};
    const std::array<Instruction, 2> plain{{{{0x3f077899, 0x2, 0x08011606, 0x000fcc00}}, Exit}};
    const auto lowered = LowerToMaxwell(guarded);
    INFO(lowered.error);
    REQUIRE(static_cast<bool>(lowered));
    const auto reference = LowerToMaxwell(plain);
    REQUIRE(static_cast<bool>(reference));
    const u64 shift = reference.instructions.front();
    const u64 guarded_shift = (shift & ~(u64{0xf} << 16)) | (u64{6} << 16);
    const auto& out = lowered.instructions;
    REQUIRE(std::find(out.begin(), out.end(), guarded_shift) != out.end());
}
} // namespace
