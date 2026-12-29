// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <chrono>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <unordered_set>

#include <catch2/catch_test_macros.hpp>

#include "common/zstd_compression.h"
#include "core/file_sys/nx2_shader_extract.h"
#include "core/file_sys/vfs/vfs_vector.h"
#include "shader_recompiler/exception.h"
#include "video_core/nx2_precompile.h"
#include "video_core/nx2_recipe.h"
#include "video_core/renderer_vulkan/vk_pipeline_cache.h"
#include "video_core/shader_environment.h"
#include "video_core/shader_warm/shader_archives.h"
#include "video_core/shader_warm/shader_warm_builder.h"
#include "video_core/shader_warm/warm_records.h"

namespace {

namespace ShaderWarm = VideoCommon::ShaderWarm;
using Settings::PrecacheShaders;

struct TempDir {
    std::filesystem::path path;
    TempDir() {
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        path = std::filesystem::temp_directory_path() /
               ("eden-shader-precache-" + std::to_string(stamp));
        std::filesystem::create_directories(path);
    }
    ~TempDir() {
        std::error_code error;
        std::filesystem::remove_all(path, error);
    }
};

void WriteBytes(const std::filesystem::path& file, std::string_view bytes) {
    std::ofstream out(file, std::ios::binary | std::ios::trunc);
    out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
}

} // Anonymous namespace

TEST_CASE("ShaderPrecache: the setting decides whether the boot precaches", "[video_core]") {
    STATIC_REQUIRE_FALSE(ShaderWarm::PrecacheBeforeStart(PrecacheShaders::Off, false));
    STATIC_REQUIRE_FALSE(ShaderWarm::PrecacheBeforeStart(PrecacheShaders::Off, true));
    STATIC_REQUIRE_FALSE(ShaderWarm::PrecacheBeforeStart(PrecacheShaders::Ask, false));
    STATIC_REQUIRE(ShaderWarm::PrecacheBeforeStart(PrecacheShaders::Ask, true));
    STATIC_REQUIRE(ShaderWarm::PrecacheBeforeStart(PrecacheShaders::Always, false));
    STATIC_REQUIRE(ShaderWarm::PrecacheBeforeStart(PrecacheShaders::Always, true));
}

TEST_CASE("ShaderPrecache: launch requests are taken once", "[video_core]") {
    ShaderWarm::RequestWarmBeforeStart(true);
    REQUIRE(ShaderWarm::TakeWarmBeforeStart());
    REQUIRE_FALSE(ShaderWarm::TakeWarmBeforeStart());

    ShaderWarm::RequestSkipWarm();
    REQUIRE(ShaderWarm::TakeSkipWarm());
    REQUIRE_FALSE(ShaderWarm::TakeSkipWarm());

    // A skip pressed during an earlier launch does not skip the next one.
    ShaderWarm::RequestSkipWarm();
    ShaderWarm::RequestWarmBeforeStart(true);
    REQUIRE_FALSE(ShaderWarm::TakeSkipWarm());
    REQUIRE(ShaderWarm::TakeWarmBeforeStart());
}

TEST_CASE("ShaderPrecache: the marker matches only the same file and driver", "[video_core]") {
    TempDir dir;
    const auto warm = dir.path / "warm-compute.bin";
    REQUIRE_FALSE(ShaderWarm::CurrentWarmStamp(warm, 0, 1, 2, 3).has_value());
    REQUIRE_FALSE(ShaderWarm::ReadWarmMarker(warm).has_value());

    WriteBytes(warm, "precache");
    const auto stamp = ShaderWarm::CurrentWarmStamp(warm, 12, 0x1234, 0x2206, 53);
    REQUIRE(stamp.has_value());
    REQUIRE(stamp->size == 8);
    REQUIRE(ShaderWarm::WriteWarmMarker(warm, *stamp));
    REQUIRE(ShaderWarm::WarmMarkerPath(warm) == dir.path / "warm-compute.done");

    const auto marker = ShaderWarm::ReadWarmMarker(warm);
    REQUIRE(marker.has_value());
    REQUIRE(marker->entries == 12);
    // The entry count is informative: a stamp taken before reading the file still matches.
    REQUIRE(marker->Matches(*ShaderWarm::CurrentWarmStamp(warm, 0, 0x1234, 0x2206, 53)));
    REQUIRE_FALSE(marker->Matches(*ShaderWarm::CurrentWarmStamp(warm, 12, 0x1235, 0x2206, 53)));
    REQUIRE_FALSE(marker->Matches(*ShaderWarm::CurrentWarmStamp(warm, 12, 0x1234, 0x2207, 53)));
    REQUIRE_FALSE(marker->Matches(*ShaderWarm::CurrentWarmStamp(warm, 12, 0x1234, 0x2206, 54)));

    WriteBytes(warm, "a rebuilt precache");
    REQUIRE_FALSE(marker->Matches(*ShaderWarm::CurrentWarmStamp(warm, 12, 0x1234, 0x2206, 53)));
}

TEST_CASE("ShaderPrecache: precached pipelines are kept per driver", "[video_core]") {
    TempDir dir;
    const auto file = dir.path / "precache-graphics.bin";
    const ShaderWarm::DriverStamp stamp{0x1234, 0x2206, 53};
    REQUIRE(ShaderWarm::ReadPrecachedPipelines(file, stamp).empty());

    const std::unordered_set<u64> hashes{1, 0xfedcba9876543210ULL, 42};
    REQUIRE(ShaderWarm::WritePrecachedPipelines(file, stamp, hashes));
    REQUIRE(ShaderWarm::ReadPrecachedPipelines(file, stamp) == hashes);
    REQUIRE(ShaderWarm::ReadPrecachedPipelines(file, {0x1235, 0x2206, 53}).empty());
    REQUIRE(ShaderWarm::ReadPrecachedPipelines(file, {0x1234, 0x2207, 53}).empty());
    REQUIRE(ShaderWarm::ReadPrecachedPipelines(file, {0x1234, 0x2206, 54}).empty());

    // A truncated file keeps the hashes it holds in full.
    std::filesystem::resize_file(file, std::filesystem::file_size(file) - 4);
    REQUIRE(ShaderWarm::ReadPrecachedPipelines(file, stamp).size() == 2);
}

TEST_CASE("ShaderPrecache: the entry count belongs to a file of one size", "[video_core]") {
    TempDir dir;
    const auto warm = dir.path / "warm-compute.bin";
    WriteBytes(warm, "0123456789");
    REQUIRE(ShaderWarm::ReadWarmCount(warm) == 0);

    WriteBytes(ShaderWarm::WarmCountPath(warm), "345 10\n");
    REQUIRE(ShaderWarm::ReadWarmCount(warm) == 345);

    WriteBytes(warm, "01234567890");
    REQUIRE(ShaderWarm::ReadWarmCount(warm) == 0);
}

TEST_CASE("ShaderPrecache: a compute entry reads back like a pipeline cache entry",
          "[video_core]") {
    ShaderWarm::LoweredCode lowered;
    lowered.code.resize(16 * sizeof(u64));
    for (size_t i = 0; i < lowered.code.size(); ++i) {
        lowered.code[i] = static_cast<u8>(i * 7 + 1);
    }
    lowered.texture_buffer = 3;
    const ShaderWarm::ComputeControl control{{64, 2, 1}, 1024, 256};
    ShaderWarm::ComputeKey key_bytes{};
    const auto entry = ShaderWarm::ComputeEntry(lowered, control, key_bytes);

    TempDir dir;
    const auto file = dir.path / "entry.bin";
    WriteBytes(file, std::string_view{reinterpret_cast<const char*>(entry.data()), entry.size()});

    std::ifstream in(file, std::ios::binary);
    in.exceptions(std::ifstream::failbit);
    u32 num_envs{};
    in.read(reinterpret_cast<char*>(&num_envs), sizeof(num_envs));
    REQUIRE(num_envs == 1);
    VideoCommon::FileEnvironment env;
    env.Deserialize(in, static_cast<std::streamoff>(entry.size()));
    Vulkan::ComputePipelineCacheKey key{};
    static_assert(sizeof(key) == sizeof(key_bytes));
    in.read(reinterpret_cast<char*>(&key), sizeof(key));
    REQUIRE(in.tellg() == static_cast<std::streamoff>(entry.size()));

    REQUIRE(env.ShaderStage() == Shader::Stage::Compute);
    REQUIRE(env.WorkgroupSize() == control.workgroup);
    REQUIRE(env.SharedMemorySize() == control.shared_memory);
    REQUIRE(env.LocalMemorySize() == control.local_memory);
    REQUIRE(env.TextureBoundBuffer() == 3);
    REQUIRE(std::memcmp(&key, key_bytes.data(), sizeof(key)) == 0);
    REQUIRE(key.unique_hash == ShaderWarm::StageHash(lowered.code));
    REQUIRE(key.shared_memory_size == control.shared_memory);
    REQUIRE(key.workgroup_size == control.workgroup);

    // The entry has no recorded reads: without guesses they are errors, with them the guesses.
    REQUIRE_THROWS_AS(env.ReadCbufValue(0, 0x40), Shader::LogicError);
    static const VideoCommon::GuessMissing guess{};
    env.SetGuessMissing(&guess);
    REQUIRE(env.ReadCbufValue(0, 0x40) == guess.cbuf_bank0);
    REQUIRE(env.ReadCbufValue(3, 0x40) == guess.cbuf_other);
    REQUIRE(env.ReadTextureType(5) == guess.texture_type);
    REQUIRE(env.IsCbufStorageBufferPointer(0, 0x10) == guess.storage_pointer_bank0);
    REQUIRE(env.IsCbufStorageBufferPointer(1, 0x10) == guess.storage_pointer_other);
}

TEST_CASE("ShaderPrecache: a program naming no texture bank reads bank 0", "[video_core]") {
    ShaderWarm::LoweredCode lowered;
    lowered.code.resize(16 * sizeof(u64));
    ShaderWarm::ComputeKey key{};
    const auto entry = ShaderWarm::ComputeEntry(lowered, {{1, 1, 1}, 0, 0}, key);
    u32 texture_bound{};
    // num_envs, then six u64 counts and local memory before the texture bank.
    std::memcpy(&texture_bound, entry.data() + 4 + 6 * 8 + 4, sizeof(texture_bound));
    REQUIRE(texture_bound == 0);
}

TEST_CASE("ShaderPrecache: every container the archive walker reads is discovered",
          "[video_core]") {
    using ShaderWarm::ClassifyGameFile;
    using ShaderWarm::GameFileKind;
    for (const char* path : {"Shader/Model.product.nin_ounce_nvn2.bfsha.zs",
                             "Shader/Model.bfsha", "Pack/Shaders.nin_ounce_nvn2.release.sarc.zs",
                             "Pack/Shaders.release.sarc", "Shader/Loose.bnsh",
                             "Shader/Loose.bnsh.zs", "Shader/Bundle.cgsb", "Shader/Bundle.cgsb.zs",
                             "Shader/Program.shn", "Shader/Program.shn.zs", "Shader/Archive.sharcb",
                             "Shader/Archive.sharcb.zs", "Shader/UPPER.BNSH", "Effect/Fx.bfsha.zs"}) {
        INFO(path);
        REQUIRE(ClassifyGameFile(path) == GameFileKind::ShaderArchive);
    }
    REQUIRE(ClassifyGameFile("Effect/Fx.nin_ounce_nvn2.vsetb.byml.zs") == GameFileKind::Effect);
    REQUIRE(ClassifyGameFile("Pack/ZsDic.pack.zs") == GameFileKind::ZstdDictionaries);
    for (const char* path :
         {"Effect/Sub/Fx.vsetb.byml.zs", "Model/Fx.vsetb.byml.zs", "Effect/Fx.vsetb.byml",
          "Model/Tex.bntx.zs", "Model/Mesh.bfres.zs", "Asset/assets_a000.dat",
          "Bin/Nvn2-upper_left.ndsr", "Shader/notes.shn.txt", "Shader/bnsh"}) {
        INFO(path);
        REQUIRE(ClassifyGameFile(path) == GameFileKind::Other);
    }
}

TEST_CASE("ShaderPrecache: programs that cannot be lowered are refused", "[video_core]") {
    ShaderWarm::LoweredCode lowered;
    REQUIRE(ShaderWarm::LowerProgram({}, lowered).has_value());
    const std::array<u8, 15> partial{};
    REQUIRE(ShaderWarm::LowerProgram(partial, lowered).has_value());
    // One instruction with no exit: not a complete program.
    const std::array<u8, 16> no_exit{};
    REQUIRE(ShaderWarm::LowerProgram(no_exit, lowered).has_value());
    REQUIRE(lowered.code.empty());
}

TEST_CASE("ShaderPrecache: v54 recipe upgrades cleanly to pipeline cache v55 and v56",
          "[video_core]") {
    std::vector<u8> body;
    auto put = [&](const auto& v) {
        const auto* p = reinterpret_cast<const u8*>(&v);
        body.insert(body.end(), p, p + sizeof(v));
    };
    put(u32{1});                        // Format
    put(u64{0x0400486024DEC000ULL});    // OoT title ID
    put(u32{0});                        // game_version
    put(u32{54});                       // v54 cache_version
    put(u32{0});                        // program_count
    put(u32{0});                        // fact_count
    put(u32{1});                        // state_count

    constexpr size_t state_v54 = 1008;
    constexpr size_t split = 72;
    std::vector<u8> old_state(state_v54, u8{0x5A});
    old_state[0] = 0x11;
    old_state[split - 1] = 0x22;
    old_state[split] = 0x33;
    old_state[state_v54 - 1] = 0x44;
    body.insert(body.end(), old_state.begin(), old_state.end());
    put(u32{0}); // record_count

    const auto compressed = Common::Compression::CompressDataZSTD(body.data(), body.size(), 3);
    std::vector<u8> recipe;
    constexpr std::string_view magic{"NX2RCP01"};
    recipe.insert(recipe.end(), magic.begin(), magic.end());
    const u32 uncompressed_size = static_cast<u32>(body.size());
    const auto* sp = reinterpret_cast<const u8*>(&uncompressed_size);
    recipe.insert(recipe.end(), sp, sp + sizeof(u32));
    recipe.insert(recipe.end(), 4, u8{0});
    recipe.insert(recipe.end(), compressed.begin(), compressed.end());

    const auto header = VideoCommon::Nx2Recipe::ReadHeader(recipe);
    REQUIRE(header.has_value());
    REQUIRE(header->cache_version == 54);

    for (const u32 cache_version : {55u, 56u}) {
        INFO(cache_version);
        // Put the v54 recipe in a temp folder and verify FindRecipe accepts it for this build.
        TempDir dir;
        WriteBytes(dir.path / "oot.nx2recipe",
                   std::string_view{reinterpret_cast<const char*>(recipe.data()), recipe.size()});
        const auto found = VideoCommon::Nx2Precompile::FindRecipe(0x0400486024DEC000ULL, dir.path,
                                                                  cache_version);
        REQUIRE(found.has_value());
        REQUIRE(found->header.cache_version == 54);

        FileSys::Nx2ShaderExtract::Result extracted{};
        VideoCommon::Nx2Recipe::Report report{};
        const auto precompiled =
            VideoCommon::Nx2Recipe::Assemble(recipe, extracted, cache_version, report, 1);
        REQUIRE(precompiled.size() >= 24);
        REQUIRE(std::memcmp(precompiled.data(), "NX2PREP1", 8) == 0);
        u32 out_version = 0;
        std::memcpy(&out_version, precompiled.data() + 8, sizeof(u32));
        REQUIRE(out_version == cache_version);
    }
}

TEST_CASE("ShaderPrecache: ReadProgramFingerprints, AssembleToFile, and skip state",
          "[video_core]") {
    std::vector<u8> body;
    auto put = [&](const auto& v) {
        const auto* p = reinterpret_cast<const u8*>(&v);
        body.insert(body.end(), p, p + sizeof(v));
    };
    put(u32{1});                     // Format
    put(u64{0x0400486024DEC000ULL}); // Title ID
    put(u32{0});                     // game_version
    put(u32{55});                    // cache_version
    put(u32{2});                     // program_count
    put(u64{0x1122334455667788ULL}); // program 0 fingerprint
    put(u8{0});                      // Vertex
    put(u8{0});
    put(u8{0});
    put(u8{0});
    put(u64{0xAABBCCDDEEFF0011ULL}); // program 1 fingerprint
    put(u8{4});                      // Fragment
    put(u8{0});
    put(u8{0});
    put(u8{0});
    put(u32{0}); // fact_count
    put(u32{0}); // state_count
    put(u32{0}); // record_count

    const auto compressed = Common::Compression::CompressDataZSTD(body.data(), body.size(), 3);
    std::vector<u8> recipe;
    constexpr std::string_view magic{"NX2RCP01"};
    recipe.insert(recipe.end(), magic.begin(), magic.end());
    const u32 uncompressed_size = static_cast<u32>(body.size());
    const auto* sp = reinterpret_cast<const u8*>(&uncompressed_size);
    recipe.insert(recipe.end(), sp, sp + sizeof(u32));
    recipe.insert(recipe.end(), 4, u8{0});
    recipe.insert(recipe.end(), compressed.begin(), compressed.end());

    const auto fingerprints = VideoCommon::Nx2Recipe::ReadProgramFingerprints(recipe);
    REQUIRE(fingerprints.has_value());
    REQUIRE(fingerprints->size() == 2);
    REQUIRE(fingerprints->contains(0x1122334455667788ULL));
    REQUIRE(fingerprints->contains(0xAABBCCDDEEFF0011ULL));
    REQUIRE_FALSE(VideoCommon::Nx2Recipe::ReadProgramFingerprints(std::span<const u8>{recipe}.first(8))
                      .has_value());

    TempDir dir;
    WriteBytes(dir.path / "oot.nx2recipe",
               std::string_view{reinterpret_cast<const char*>(recipe.data()), recipe.size()});
    REQUIRE(VideoCommon::Nx2Precompile::NeedsAssembly(0x0400486024DEC000ULL, dir.path, 55));

    FileSys::Nx2ShaderExtract::Result extracted{};
    VideoCommon::Nx2Recipe::Report report_mem{};
    const auto expected_bytes = VideoCommon::Nx2Recipe::Assemble(recipe, extracted, 55, report_mem, 1);
    REQUIRE(expected_bytes.size() >= 24);

    const auto streamed_path = dir.path / "streamed.nx2prep";
    VideoCommon::Nx2Recipe::Report report_file{};
    REQUIRE(VideoCommon::Nx2Recipe::AssembleToFile(recipe, extracted, 55, streamed_path, report_file,
                                                   1));
    std::ifstream in(streamed_path, std::ios::binary | std::ios::ate);
    REQUIRE(in.is_open());
    const auto file_size = static_cast<size_t>(in.tellg());
    in.seekg(0);
    std::vector<u8> streamed_bytes(file_size);
    in.read(reinterpret_cast<char*>(streamed_bytes.data()), static_cast<std::streamsize>(file_size));
    REQUIRE(streamed_bytes == expected_bytes);

    const auto canceled_path = dir.path / "canceled.nx2prep";
    VideoCommon::Nx2Recipe::Report report_cancel{};
    REQUIRE_FALSE(VideoCommon::Nx2Recipe::AssembleToFile(
        recipe, extracted, 55, canceled_path, report_cancel, 1, [] { return true; }));
    REQUIRE_FALSE(std::filesystem::exists(canceled_path));

    // Empty filter set stops extraction immediately without reading non-shader media files.
    auto dummy_audio = std::make_shared<FileSys::VectorVfsFile>(
        std::vector<u8>(64, u8{0xAA}), "bgm_stream.wem");
    auto root = std::make_shared<FileSys::VectorVfsDirectory>(
        std::vector<FileSys::VirtualFile>{dummy_audio}, std::vector<FileSys::VirtualDir>{},
        "romfs");
    std::vector<FileSys::VirtualDir> roots{root};
    std::unordered_set<u64> non_matching_filter{0x1122334455667788ULL};
    const auto skipped_extract =
        FileSys::Nx2ShaderExtract::Extract(roots, 1, nullptr, {}, &non_matching_filter);
    REQUIRE(skipped_extract.programs.empty());
    REQUIRE(skipped_extract.stats.file_bytes == 0);

    // Non-clearing SkipRequested() stays true until TakeSkipWarm() consumes it.
    std::ignore = ShaderWarm::TakeSkipWarm();
    REQUIRE_FALSE(ShaderWarm::SkipRequested());
    ShaderWarm::RequestSkipWarm();
    REQUIRE(ShaderWarm::SkipRequested());
    REQUIRE(ShaderWarm::SkipRequested());
    REQUIRE(ShaderWarm::TakeSkipWarm());
    REQUIRE_FALSE(ShaderWarm::SkipRequested());
}
