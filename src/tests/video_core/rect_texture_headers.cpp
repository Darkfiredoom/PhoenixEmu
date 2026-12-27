// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <catch2/catch_test_macros.hpp>

#include "video_core/shader_environment.h"

TEST_CASE("Each mix of pixel and normalized coordinates needs a translation of its own",
          "[shader_environment][rect_textures]") {
    // Two textures the first translation sampled at pixel coordinates
    using Headers = VideoCommon::RectTextureHeaders;
    const Headers both{.count = 2, .rect = 0b11, .bound = 0b11};
    const Headers first{.count = 2, .rect = 0b01, .bound = 0b11};
    const Headers none{.count = 2, .rect = 0b00, .bound = 0b11};
    const Headers first_and_null{.count = 2, .rect = 0b01, .bound = 0b01};
    CHECK(both.Fit(both.AllRect()));
    CHECK_FALSE(first.Fit(first.AllRect()));
    CHECK_FALSE(first.Fit(none.rect));
    CHECK(first.Fit(first.rect));
    CHECK_FALSE(none.Fit(first.rect));
    CHECK(first_and_null.Fit(both.rect));
    CHECK(first_and_null.Fit(first.rect));
    CHECK_FALSE(first_and_null.Fit(none.rect));
}
