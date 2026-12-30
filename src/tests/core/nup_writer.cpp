// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <catch2/catch_test_macros.hpp>

#include <array>
#include <atomic>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <string>
#include <vector>

#include <fmt/format.h>
#include <openssl/evp.h>

#include "common/cpu_features.h"
#include "common/fs/file.h"
#include "common/hex_util.h"
#include "common/scope_exit.h"
#include "common/settings.h"
#include "core/core.h"
#include "core/file_sys/common_funcs.h"
#include "core/file_sys/content_archive.h"
#include "core/file_sys/nup_container.h"
#include "core/file_sys/nup_writer.h"
#include "core/file_sys/romfs.h"
#include "core/file_sys/control_metadata.h"
#include "core/file_sys/registered_cache.h"
#include "core/file_sys/romfs_factory.h"
#include "core/file_sys/savedata_factory.h"
#include "core/file_sys/vfs/vfs_real.h"
#include "core/file_sys/vfs/vfs_vector.h"
#include "core/frontend/emu_window.h"
#include "core/frontend/graphics_context.h"
#include "core/hle/kernel/k_system_control.h"
#include "core/hle/service/am/applet_manager.h"
#include "core/loader/nup.h"
#include "tests/common/host_memory_test_access.h"
#include "tests/core/nup_spill_test.h"
#include "tests/core/system_test_context.h"

namespace {

namespace fs = std::filesystem;
using FileSys::NupContainer;

struct TempDir {
    fs::path path = fs::temp_directory_path() /
                    ("nup-test-" +
                     std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    TempDir() {
        fs::create_directories(path);
    }
    ~TempDir() {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
};

void Put(const fs::path& p, std::string_view value) {
    fs::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary) << value;
}

std::string ReadAll(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}

std::string Read(const FileSys::VirtualFile& f) {
    std::string out(f->GetSize(), '\0');
    f->Read(reinterpret_cast<u8*>(out.data()), out.size(), 0);
    return out;
}

// Enough of an NPDM for the packer: the program ID at ACI0 + 0x10.
std::string Npdm(u64 program_id) {
    std::string npdm(0x100, '\0');
    npdm.replace(0x80, 4, "ACI0");
    for (int i = 0; i < 8; ++i) {
        npdm[0x90 + i] = static_cast<char>(program_id >> (8 * i));
    }
    return npdm;
}

std::array<u8, 32> Sha256(std::string_view data) {
    std::array<u8, 32> out{};
    unsigned int length{};
    EVP_Digest(data.data(), data.size(), out.data(), &length, EVP_sha256(), nullptr);
    return out;
}

u64 Le(const std::string& buf, size_t at, size_t bytes) {
    u64 value = 0;
    for (size_t i = 0; i < bytes; ++i) {
        value |= static_cast<u64>(static_cast<u8>(buf[at + i])) << (8 * i);
    }
    return value;
}

struct RawFile {
    std::string name;
    u64 size;
    std::array<u8, 32> sha256;
    u64 extent_offset;
    u64 extent_size;
    u8 codec;
};

// Reads the file records straight from the TOC, which NupContainer does not expose.
std::vector<RawFile> RawFiles(const std::string& nup) {
    const u64 toc = Le(nup, 0x08, 8);
    const u64 packages = Le(nup, toc + 0x04, 4);
    const u64 dirs = Le(nup, toc + 0x08, 8);
    const u64 files = Le(nup, toc + 0x10, 8);
    const u64 pool = toc + Le(nup, toc + 0x18, 8);
    std::vector<RawFile> out;
    u64 pos = toc + 0x30 + packages * 0x40 + dirs * 0x18;
    for (u64 i = 0; i < files; ++i, pos += 0x50) {
        RawFile file{nup.substr(pool + Le(nup, pos, 4), Le(nup, pos + 4, 4)),
                     Le(nup, pos + 0x08, 8),
                     {},
                     Le(nup, pos + 0x10, 8),
                     Le(nup, pos + 0x18, 8),
                     static_cast<u8>(nup[pos + 0x40])};
        std::copy_n(nup.begin() + static_cast<std::ptrdiff_t>(pos + 0x20), 32,
                    file.sha256.begin());
        out.push_back(file);
    }
    return out;
}

// Every file under `dir` with its contents, keyed by its path relative to `dir`.
std::map<std::string, std::string> SourceTree(const fs::path& dir) {
    std::map<std::string, std::string> out;
    for (const auto& entry : fs::recursive_directory_iterator(dir)) {
        if (entry.is_regular_file() && entry.path().filename() != ".listing") {
            out[fs::relative(entry.path(), dir).generic_string()] = ReadAll(entry.path());
        }
    }
    return out;
}

void PackedTree(const FileSys::VirtualDir& dir, const std::string& prefix,
                std::map<std::string, std::string>& out) {
    if (dir == nullptr) {
        return;
    }
    for (const auto& file : dir->GetFiles()) {
        out[prefix + file->GetName()] = Read(file);
    }
    for (const auto& sub : dir->GetSubdirectories()) {
        PackedTree(sub, prefix + sub->GetName() + "/", out);
    }
}

std::map<std::string, std::string> PackedTree(const FileSys::VirtualDir& dir) {
    std::map<std::string, std::string> out;
    PackedTree(dir, "", out);
    return out;
}

constexpr u64 TitleId = 0x0400ABCD00010000ULL;

void MakeDump(const fs::path& root) {
    Put(root / "Base/ExeFS/main", "base main");
    Put(root / "Base/ExeFS/main.npdm", Npdm(TitleId));
    Put(root / "Base/RomFS/shared.bin", std::string(5000, 's'));
    Put(root / "Base/RomFS/copy/shared.bin", std::string(5000, 's'));
    Put(root / "Base/RomFS/empty", "");
    Put(root / "Base/RomFS/.listing", "listing");
    Put(root / "Base/RomFS/System/Resource/ResourceSizeTable.Product.100.rsizetable", "rst");
    Put(root / "Base/RomFS/big.bin", std::string(64 * 1024, 'b'));
    Put(root / "Base/RomFS/random.bin", [] {
        std::string data(3000, '\0');
        u32 x = 12345;
        for (auto& c : data) {
            x = x * 1664525 + 1013904223;
            c = static_cast<char>(x >> 24);
        }
        return data;
    }());
    Put(root / "updates/65536/exefs/main", "update main");
    Put(root / "updates/65536/exefs/main.npdm", Npdm(TitleId));
    Put(root / "updates/65536/romfs/shared.bin", std::string(5000, 's'));
    Put(root / "updates/65536/romfs/System/Resource/ResourceSizeTable.Product.110.rsizetable",
        "rst");
    Put(root / "updates/65536/romfs/Zeta/a", "a");
    Put(root / "updates/65536/romfs/alpha", "alpha");
    Put(root / "updates/131072/exefs/main", "update 2 main");
    Put(root / "updates/131072/exefs/main.npdm", Npdm(TitleId));
    Put(root / "dlc/0400ABCD00011001/0/romfs/addon.bin", "addon data");
}

void SetLe(std::string& buf, size_t at, u64 value, size_t bytes) {
    for (size_t i = 0; i < bytes; ++i) {
        buf[at + i] = static_cast<char>(value >> (8 * i));
    }
}

std::string BootNpdm(u64 program_id, bool switch2) {
    const u32 shift = switch2 ? 0x100 : 0;
    std::string npdm(0x480 + shift, '\0');
    npdm.replace(0, 4, "META");
    SetLe(npdm, 0x70, 0x400 + shift, 4);
    SetLe(npdm, 0x74, 0x40, 4);
    SetLe(npdm, 0x78, 0x100, 4);
    SetLe(npdm, 0x7C, 0x240 + shift, 4);
    npdm.replace(0x300 + shift, 4, "ACID");
    SetLe(npdm, 0x320 + shift, 0x240 + shift, 4);
    SetLe(npdm, 0x324 + shift, 0x2C, 4);
    npdm.replace(0x400 + shift, 4, "ACI0");
    SetLe(npdm, 0x410 + shift, program_id, 8);
    SetLe(npdm, 0x420 + shift, 0x40, 4);
    SetLe(npdm, 0x424 + shift, 0x1C, 4);
    SetLe(npdm, 0x430 + shift, 0x60, 4);
    return npdm;
}

std::string LoaderTlv(u16 type, std::string_view value) {
    std::string bytes(8, '\0');
    SetLe(bytes, 0, type, 2);
    SetLe(bytes, 4, value.size(), 4);
    bytes += value;
    return bytes;
}

std::string LoaderLocalized(std::string_view language, std::string_view value) {
    std::string bytes(1, static_cast<char>(language.size()));
    bytes += language;
    const auto length_offset = bytes.size();
    bytes.resize(bytes.size() + 4);
    SetLe(bytes, length_offset, value.size(), 4);
    bytes += value;
    return bytes;
}

FileSys::VirtualFile LoaderMetadataFixture(const fs::path& path,
                                         const std::vector<std::string>& metadata) {
    const auto root = path / "Game";
    if (metadata.size() == 2) {
        fs::create_directories(root / "base/exefs");
        Put(root / "base/romfs/base.bin", "base");
    }
    Put(root / "updates/65536/exefs/main", "update main");
    Put(root / "updates/65536/exefs/main.npdm", Npdm(TitleId));
    Put(root / "updates/65536/romfs/update.bin", "update");
    const auto archive = path / "Game.nup";
    REQUIRE(FileSys::Nup::PackDump(root, archive) == FileSys::Nup::PackResult::Success);

    auto bytes = ReadAll(archive);
    const auto toc = Le(bytes, 8, 8);
    REQUIRE(Le(bytes, toc + 4, 4) == metadata.size());
    for (std::size_t i = 0; i < metadata.size(); ++i) {
        const auto package = toc + 0x30 + i * 0x40;
        SetLe(bytes, package + 0x20, bytes.size(), 8);
        SetLe(bytes, package + 0x28, metadata[i].size(), 4);
        bytes += metadata[i];
    }
    SetLe(bytes, 0x40, bytes.size(), 8);
    const auto hash = Sha256(std::string_view{bytes}.substr(toc, Le(bytes, 0x10, 8)));
    std::copy(hash.begin(), hash.end(), bytes.begin() + 0x18);
    auto file = std::make_shared<FileSys::VectorVfsFile>(
        std::vector<u8>(bytes.begin(), bytes.end()), "metadata.nup");
    NupContainer nup{file};
    REQUIRE(nup.GetStatus() == Loader::ResultStatus::Success);
    if (metadata.size() == 2) {
        REQUIRE(nup.FindBasePackage() == std::size_t{0});
        REQUIRE(nup.GetExeFSDir(0) == nullptr);
    } else {
        REQUIRE_FALSE(nup.FindBasePackage());
    }
    REQUIRE(nup.GetExeFSDir(metadata.size() - 1) != nullptr);
    return file;
}

// Applies `patch` to a valid archive and fixes up the TOC hash.
template <typename Patch>
FileSys::VirtualFile PatchArchive(std::string nup, Patch&& patch) {
    const u64 toc = Le(nup, 0x08, 8);
    patch(nup, toc);
    const auto hash = Sha256(std::string_view{nup}.substr(toc, Le(nup, 0x10, 8)));
    std::copy(hash.begin(), hash.end(), nup.begin() + 0x18);
    const auto data = std::vector<u8>(nup.begin(), nup.end());
    return std::make_shared<FileSys::VectorVfsFile>(data, "fixture.nup");
}

// Applies `patch` to a valid archive, fixes up the TOC hash and opens the result.
template <typename Patch>
Loader::ResultStatus StatusAfterPatch(std::string nup, Patch&& patch) {
    return NupContainer{PatchArchive(std::move(nup), std::forward<Patch>(patch))}.GetStatus();
}

} // namespace

TEST_CASE("NUP packs base, updates and add-ons and reads back through NupContainer", "[nup]") {
    TempDir t;
    const auto root = t.path / "Game";
    MakeDump(root);
    const auto archive = t.path / "Game.nup";
    FileSys::Nup::PackOptions options{.raw_threshold = 16 * 1024};
    std::string error;
    REQUIRE(FileSys::Nup::PackDump(root, archive, options, {}, nullptr, &error) ==
            FileSys::Nup::PackResult::Success);
    INFO(error);
    REQUIRE_FALSE(fs::exists(archive.string() + ".part"));

    FileSys::RealVfsFilesystem real;
    NupContainer nup{real.OpenFile(archive.string(), FileSys::OpenMode::Read)};
    REQUIRE(nup.GetStatus() == Loader::ResultStatus::Success);
    REQUIRE(nup.VerifyIntegrity({}) == Loader::ResultStatus::Success);

    const auto& packages = nup.GetPackages();
    REQUIRE(packages.size() == 4);
    REQUIRE(packages[0].kind == NupContainer::PackageKind::Base);
    REQUIRE(packages[0].title_id == TitleId);
    REQUIRE(packages[0].version == 0);
    REQUIRE(packages[0].display_version == "1.0.0");
    REQUIRE(packages[0].npdm.size() == 0x100);
    REQUIRE(packages[1].kind == NupContainer::PackageKind::Update);
    REQUIRE(packages[1].version == 65536);
    REQUIRE(packages[1].display_version == "1.1.0");
    REQUIRE(packages[1].title_id == TitleId);
    REQUIRE_FALSE(packages[1].standalone_update);
    REQUIRE(packages[2].kind == NupContainer::PackageKind::Update);
    REQUIRE(packages[2].version == 131072);
    REQUIRE(packages[2].romfs_dir == 0xFFFFFFFF);
    REQUIRE(packages[3].kind == NupContainer::PackageKind::Addon);
    REQUIRE(packages[3].title_id == 0x0400ABCD00011001ULL);
    REQUIRE(packages[3].exefs_dir == 0xFFFFFFFF);
    REQUIRE(nup.FindBestUpdatePackage() == std::size_t{2});

    REQUIRE(PackedTree(nup.GetExeFSDir(0)) == SourceTree(root / "Base/ExeFS"));
    REQUIRE(PackedTree(nup.GetRomFSDir(0)) == SourceTree(root / "Base/RomFS"));
    REQUIRE(PackedTree(nup.GetExeFSDir(1)) == SourceTree(root / "updates/65536/exefs"));
    REQUIRE(PackedTree(nup.GetRomFSDir(1)) == SourceTree(root / "updates/65536/romfs"));
    REQUIRE(PackedTree(nup.GetExeFSDir(2)) == SourceTree(root / "updates/131072/exefs"));
    REQUIRE(PackedTree(nup.GetRomFSDir(3)) == SourceTree(root / "dlc/0400ABCD00011001/0/romfs"));
    REQUIRE_FALSE(nup.GetRomFSDir(0)->GetFile(".listing"));

    const auto bytes = ReadAll(archive);
    const auto files = RawFiles(bytes);
    std::map<std::string, std::vector<RawFile>> by_name;
    for (const auto& file : files) {
        by_name[file.name].push_back(file);
        if (file.size != 0) {
            REQUIRE(file.extent_offset % 16 == 0);
        }
    }
    const auto shared = by_name.at("shared.bin");
    REQUIRE(shared.size() == 3);
    for (const auto& file : shared) {
        REQUIRE(file.sha256 == Sha256(std::string(5000, 's')));
        REQUIRE(file.codec == 1);
        REQUIRE(file.extent_offset == shared[0].extent_offset);
        REQUIRE(file.extent_size == shared[0].extent_size);
    }
    const auto& empty = by_name.at("empty").at(0);
    REQUIRE(empty.size == 0);
    REQUIRE(empty.extent_offset == 0);
    REQUIRE(empty.extent_size == 0);
    REQUIRE(empty.codec == 0);
    REQUIRE(empty.sha256 == Sha256(""));
    // Highly compressible, but above the raw threshold.
    const auto& big = by_name.at("big.bin").at(0);
    REQUIRE(big.codec == 0);
    REQUIRE(big.extent_size == 64 * 1024);
    REQUIRE(big.sha256 == Sha256(std::string(64 * 1024, 'b')));
    // Incompressible, so stored raw.
    const auto& random = by_name.at("random.bin").at(0);
    REQUIRE(random.codec == 0);
    REQUIRE(random.extent_size == 3000);
    REQUIRE_FALSE(by_name.contains(".listing"));
}

TEST_CASE("NUP reads zstd members above the memory cache through a temporary file", "[nup]") {
    TempDir t;
    const auto root = t.path / "Game";
    MakeDump(root);
    std::string large(300 * 1024, '\0');
    u32 x = 7;
    for (auto& c : large) {
        x = x * 1664525 + 1013904223;
        c = static_cast<char>('a' + (x >> 28));
    }
    Put(root / "Base/RomFS/large.bin", large);
    const auto archive = t.path / "Game.nup";
    FileSys::Nup::PackOptions options{.raw_threshold = 1024 * 1024};
    REQUIRE(FileSys::Nup::PackDump(root, archive, options) == FileSys::Nup::PackResult::Success);
    for (const auto& file : RawFiles(ReadAll(archive))) {
        if (file.name == "large.bin") {
            REQUIRE(file.codec == 1);
        }
    }

    const auto spill_dir = t.path / "spill";
    FileSys::RealVfsFilesystem real;
    {
        // Members above 32 KiB do not fit the 64 KiB cache budget and are spilled to disk.
        NupContainer nup{real.OpenFile(archive.string(), FileSys::OpenMode::Read), 64 * 1024,
                         spill_dir};
        REQUIRE(nup.GetStatus() == Loader::ResultStatus::Success);
        const auto file = nup.GetRomFSDir(0)->GetFile("large.bin");
        REQUIRE(file != nullptr);
        REQUIRE(file->GetSize() == large.size());

        std::string chunk(4096, '\0');
        for (size_t offset = 0; offset < large.size(); offset += chunk.size()) {
            const size_t count =
                file->Read(reinterpret_cast<u8*>(chunk.data()), chunk.size(), offset);
            REQUIRE(count == std::min(chunk.size(), large.size() - offset));
            REQUIRE(chunk.compare(0, count, large, offset, count) == 0);
        }
        for (const size_t offset : {size_t{0}, size_t{123456}, size_t{77}, large.size() - 5}) {
            const size_t count = file->Read(reinterpret_cast<u8*>(chunk.data()), 100, offset);
            REQUIRE(count == std::min<size_t>(100, large.size() - offset));
            REQUIRE(chunk.compare(0, count, large, offset, count) == 0);
        }
        REQUIRE(file->Read(reinterpret_cast<u8*>(chunk.data()), 10, large.size()) == 0);

        REQUIRE(NupSpillTest::SpillBytes(spill_dir) > 0);
        REQUIRE(PackedTree(nup.GetRomFSDir(0)) == SourceTree(root / "Base/RomFS"));
        REQUIRE(nup.VerifyIntegrity({}) == Loader::ResultStatus::Success);
    }
    REQUIRE(NupSpillTest::SpillBytes(spill_dir) == 0);
}

TEST_CASE("NUP rejects a TOC whose counts or offsets wrap", "[nup]") {
    TempDir t;
    const auto root = t.path / "Game";
    MakeDump(root);
    const auto archive = t.path / "Game.nup";
    REQUIRE(FileSys::Nup::PackDump(root, archive) == FileSys::Nup::PackResult::Success);
    const auto nup = ReadAll(archive);
    const auto no_patch = [](std::string&, u64) {};
    REQUIRE(StatusAfterPatch(nup, no_patch) == Loader::ResultStatus::Success);

    // 2^61 directories wrap dir_count * 0x18 back to the real record size.
    REQUIRE(StatusAfterPatch(nup, [](std::string& buf, u64 toc) {
                SetLe(buf, toc + 0x08, Le(buf, toc + 0x08, 8) + (1ULL << 61), 8);
            }) == Loader::ResultStatus::ErrorNUPBadFormat);

    const auto first_dir = [](const std::string& buf, u64 toc) {
        return toc + 0x30 + Le(buf, toc + 0x04, 4) * 0x40;
    };
    // first_child + child_count wraps to a small value.
    REQUIRE(StatusAfterPatch(nup, [&](std::string& buf, u64 toc) {
                SetLe(buf, first_dir(buf, toc) + 0x08, 0xFFFFFFFF, 4);
                SetLe(buf, first_dir(buf, toc) + 0x0C, 2, 4);
            }) == Loader::ResultStatus::ErrorNUPBadFormat);
}

TEST_CASE("NUP rejects a directory that contains its own ancestor", "[nup]") {
    TempDir t;
    const auto root = t.path / "Game";
    MakeDump(root);
    const auto archive = t.path / "Game.nup";
    REQUIRE(FileSys::Nup::PackDump(root, archive) == FileSys::Nup::PackResult::Success);

    // Give the base RomFS directory the same children as the package root, which lists it.
    REQUIRE(StatusAfterPatch(ReadAll(archive), [](std::string& buf, u64 toc) {
                const u64 dirs = toc + 0x30 + Le(buf, toc + 0x04, 4) * 0x40;
                const u64 root_dir = Le(buf, toc + 0x30 + 0x08, 4);
                const u64 romfs_dir = Le(buf, toc + 0x30 + 0x10, 4);
                const u64 root_record = dirs + root_dir * 0x18;
                const u64 romfs_record = dirs + romfs_dir * 0x18;
                SetLe(buf, romfs_record + 0x08, Le(buf, root_record + 0x08, 4), 4);
                SetLe(buf, romfs_record + 0x0C, Le(buf, root_record + 0x0C, 4), 4);
            }) == Loader::ResultStatus::ErrorNUPBadFormat);
}

TEST_CASE("NUP marks updates standalone when the dump has no base", "[nup]") {
    TempDir t;
    const auto root = t.path / "Game";
    Put(root / "updates/65536/exefs/main", "main");
    Put(root / "updates/65536/exefs/main.npdm", Npdm(TitleId));
    Put(root / "updates/65536/romfs/file", "rom");
    const auto archive = t.path / "Game.nup";
    REQUIRE(FileSys::Nup::PackDump(root, archive) == FileSys::Nup::PackResult::Success);

    FileSys::RealVfsFilesystem real;
    NupContainer nup{real.OpenFile(archive.string(), FileSys::OpenMode::Read)};
    REQUIRE(nup.GetStatus() == Loader::ResultStatus::Success);
    REQUIRE(nup.GetPackages().size() == 1);
    REQUIRE(nup.GetPackages()[0].kind == NupContainer::PackageKind::Update);
    REQUIRE(nup.GetPackages()[0].standalone_update);
    REQUIRE(nup.GetPackages()[0].title_id == TitleId);
    REQUIRE(Read(nup.GetRomFSDir(0)->GetFile("file")) == "rom");
}

TEST_CASE("NUP packs a bare exefs/romfs dump as one base", "[nup]") {
    TempDir t;
    const auto root = t.path / "Game";
    Put(root / "ExeFS/main", "main");
    Put(root / "ExeFS/main.npdm", Npdm(TitleId));
    Put(root / "RomFS/file", "rom");
    Put(root / "notes.txt", "extra");
    const auto archive = t.path / "Game.nup";
    REQUIRE(FileSys::Nup::PackDump(root, archive) == FileSys::Nup::PackResult::Success);

    FileSys::RealVfsFilesystem real;
    NupContainer nup{real.OpenFile(archive.string(), FileSys::OpenMode::Read)};
    REQUIRE(nup.GetStatus() == Loader::ResultStatus::Success);
    REQUIRE(nup.GetPackages().size() == 1);
    REQUIRE(nup.GetPackages()[0].kind == NupContainer::PackageKind::Base);
    REQUIRE_FALSE(nup.GetPackages()[0].standalone_update);
    REQUIRE(Read(nup.GetExeFSDir(0)->GetFile("main")) == "main");
    REQUIRE(Read(nup.GetRomFSDir(0)->GetFile("file")) == "rom");
    const auto files = RawFiles(ReadAll(archive));
    REQUIRE(std::ranges::count(files, std::string{"notes.txt"}, &RawFile::name) == 1);
}

TEST_CASE("NUP low storage resumes and deletes the packed sources", "[nup]") {
    TempDir t;
    const auto root = t.path / "Game";
    MakeDump(root);
    const auto copy = t.path / "copy" / "Game";
    fs::create_directories(copy);
    fs::copy(root, copy, fs::copy_options::recursive);
    const auto archive = t.path / "Game.nup";

    std::atomic_bool cancel = false;
    bool cancelled = false;
    FileSys::Nup::PackOptions options{.delete_sources = true, .chunk_bytes = 1};
    auto result = FileSys::Nup::PackDump(
        root, archive, options,
        [&](const auto& p) {
            if (p.files_done >= 4 && !cancelled) {
                cancel = true;
                cancelled = true;
            }
        },
        &cancel);
    REQUIRE(result == FileSys::Nup::PackResult::Cancelled);
    REQUIRE(FileSys::Nup::HasResumableJournal(archive));
    REQUIRE_FALSE(fs::exists(root / "Base/ExeFS/main"));
    REQUIRE_FALSE(fs::exists(root / "Base/ExeFS/main.npdm"));

    cancel = false;
    std::string error;
    REQUIRE(FileSys::Nup::PackDump(root, archive, options, {}, &cancel, &error) ==
            FileSys::Nup::PackResult::Success);
    INFO(error);
    REQUIRE_FALSE(fs::exists(archive.string() + ".journal"));
    REQUIRE_FALSE(fs::exists(archive.string() + ".part"));
    REQUIRE_FALSE(fs::exists(root / "Base/ExeFS"));
    REQUIRE_FALSE(fs::exists(root / "updates"));
    REQUIRE_FALSE(fs::exists(root / "dlc"));
    // The listing is not packed, so it is left behind with the folders holding it.
    REQUIRE(ReadAll(root / "Base/RomFS/.listing") == "listing");
    REQUIRE_FALSE(fs::exists(root / "Base/RomFS/shared.bin"));

    FileSys::RealVfsFilesystem real;
    NupContainer nup{real.OpenFile(archive.string(), FileSys::OpenMode::Read)};
    REQUIRE(nup.GetStatus() == Loader::ResultStatus::Success);
    REQUIRE(nup.VerifyIntegrity({}) == Loader::ResultStatus::Success);
    REQUIRE(nup.GetPackages().size() == 4);
    const auto npdm = Npdm(TitleId);
    REQUIRE(nup.GetPackages()[0].npdm == std::vector<u8>(npdm.begin(), npdm.end()));
    REQUIRE(PackedTree(nup.GetRomFSDir(0)) == SourceTree(copy / "Base/RomFS"));
    REQUIRE(PackedTree(nup.GetRomFSDir(1)) == SourceTree(copy / "updates/65536/romfs"));

    // The resumed archive matches one packed in a single pass.
    const auto again = t.path / "again.nup";
    REQUIRE(FileSys::Nup::PackDump(copy, again) == FileSys::Nup::PackResult::Success);
    REQUIRE(ReadAll(archive) == ReadAll(again));
}

TEST_CASE("NUP rejects overwrite and a dump without NPDM", "[nup]") {
    TempDir t;
    const auto root = t.path / "Game";
    Put(root / "exefs/main", "main");
    Put(root / "romfs/a", "rom");
    const auto archive = t.path / "out.nup";
    Put(archive, "existing");
    REQUIRE(FileSys::Nup::PackDump(root, archive) == FileSys::Nup::PackResult::IoError);
    REQUIRE(ReadAll(archive) == "existing");
    fs::remove(archive);
    REQUIRE(FileSys::Nup::PackDump(root, archive) == FileSys::Nup::PackResult::InvalidSource);
    REQUIRE_FALSE(fs::exists(archive.string() + ".part"));
}

// Archives are meant to be byte-identical on every platform. A change to this hash means
// packing a dump no longer reproduces archives made by earlier builds (for example after a zstd
// update), so make it deliberately.
TEST_CASE("NUP output is reproducible", "[nup]") {
    TempDir t;
    const auto root = t.path / "Game";
    MakeDump(root);
    // Large and compressible, so it covers what used to be zstd's multithreaded path.
    Put(root / "Base/RomFS/large.bin", [] {
        std::string data(20 * 1024 * 1024, '\0');
        u32 x = 1;
        for (auto& c : data) {
            x = x * 1664525 + 1013904223;
            c = static_cast<char>('a' + (x >> 28));
        }
        return data;
    }());
    const auto archive = t.path / "Game.nup";
    REQUIRE(FileSys::Nup::PackDump(root, archive) == FileSys::Nup::PackResult::Success);

    std::string hex;
    for (const u8 b : Sha256(ReadAll(archive))) {
        hex += fmt::format("{:02x}", b);
    }
    // The mixed-case Base/RomFS directory supplies base version 1.0.0 on every platform.
    REQUIRE(hex == "718231e0974ca04c7be7bd6ed4334015b777c6e5f1ed51de23f899f81ee004ab");
}

TEST_CASE("NUP writes metadata overrides to the base and the newest update", "[nup]") {
    TempDir t;
    const auto root = t.path / "Game";
    MakeDump(root);
    const auto probed = FileSys::Nup::ProbeMetadata(root);
    REQUIRE(probed.title_name.empty());
    REQUIRE(probed.icon.empty());
    // The version comes from the RomFS resource size table of the newest update that has one.
    REQUIRE(probed.display_version == "1.1.0");
    REQUIRE(probed.version_source == "update 65536");

    FileSys::Nup::PackOptions options;
    options.metadata.title_name = "Custom Name";
    options.metadata.icon = {0xFF, 0xD8, 0xFF, 0xD9};
    options.metadata.display_version = "9.8.7";
    const auto archive = t.path / "Game.nup";
    REQUIRE(FileSys::Nup::PackDump(root, archive, options) == FileSys::Nup::PackResult::Success);

    FileSys::RealVfsFilesystem real;
    NupContainer nup{real.OpenFile(archive.string(), FileSys::OpenMode::Read)};
    REQUIRE(nup.GetStatus() == Loader::ResultStatus::Success);
    const auto& packages = nup.GetPackages();
    REQUIRE(packages.size() == 4);
    REQUIRE(packages[0].title_name == "Custom Name");
    REQUIRE(packages[0].icon == options.metadata.icon);
    REQUIRE(packages[0].display_version == "9.8.7");
    REQUIRE(packages[2].version == 131072);
    REQUIRE(packages[2].display_version == "9.8.7");
    REQUIRE(packages[1].display_version == "1.1.0");
}

TEST_CASE("NUP probes the version from the game data list tag", "[nup]") {
    TempDir t;
    const auto root = t.path / "Game";
    Put(root / "base/exefs/main", "main");
    Put(root / "base/exefs/main.npdm", Npdm(TitleId));
    Put(root / "base/romfs/GameData/GameDataList.Product.100.byml.zs", "x");
    Put(root / "base/romfs/System/Resource/ResourceSizeTable.Product.rsizetable.zs", "x");
    Put(root / "updates/458752/exefs/main", "main");
    Put(root / "updates/458752/exefs/main.npdm", Npdm(TitleId));
    Put(root / "updates/458752/romfs/GameData/GameDataList.Product.320.byml.zs", "x");
    Put(root / "updates/458752/romfs/GameData/GameDataList.Product.320.revision.txt", "1");

    auto probed = FileSys::Nup::ProbeMetadata(root);
    REQUIRE(probed.display_version == "3.2.0");
    REQUIRE(probed.version_source == "update 458752");

    fs::remove_all(root / "updates");
    probed = FileSys::Nup::ProbeMetadata(root);
    REQUIRE(probed.display_version == "1.0.0");
    REQUIRE(probed.version_source == "base");
}

TEST_CASE("NUP extracts a full dump and repacks it", "[nup]") {
    TempDir t;
    const auto root = t.path / "Game";
    MakeDump(root);
    const auto archive = t.path / "Game.nup";
    REQUIRE(FileSys::Nup::PackDump(root, archive) == FileSys::Nup::PackResult::Success);

    const auto out = t.path / "Extracted";
    std::string error;
    REQUIRE(FileSys::Nup::ExtractNup(archive, out, {}, nullptr, &error) ==
            FileSys::Nup::ExtractResult::Success);
    INFO(error);
    REQUIRE(SourceTree(out / "base/romfs") == SourceTree(root / "Base/RomFS"));
    REQUIRE(SourceTree(out / "base/exefs") == SourceTree(root / "Base/ExeFS"));
    REQUIRE(SourceTree(out / "updates/65536/romfs") == SourceTree(root / "updates/65536/romfs"));
    REQUIRE(SourceTree(out / "updates/65536/exefs") == SourceTree(root / "updates/65536/exefs"));
    REQUIRE(SourceTree(out / "updates/131072/exefs") ==
            SourceTree(root / "updates/131072/exefs"));
    REQUIRE(SourceTree(out / "dlc/0400ABCD00011001/0/romfs") ==
            SourceTree(root / "dlc/0400ABCD00011001/0/romfs"));

    const auto repacked = t.path / "Repacked.nup";
    REQUIRE(FileSys::Nup::PackDump(out, repacked) == FileSys::Nup::PackResult::Success);
    FileSys::RealVfsFilesystem real;
    FileSys::NupContainer original{real.OpenFile(archive.string(), FileSys::OpenMode::Read)};
    FileSys::NupContainer copy{real.OpenFile(repacked.string(), FileSys::OpenMode::Read)};
    REQUIRE(original.GetStatus() == Loader::ResultStatus::Success);
    REQUIRE(copy.GetStatus() == Loader::ResultStatus::Success);
    REQUIRE(original.GetPackages().size() == copy.GetPackages().size());
    REQUIRE(copy.VerifyIntegrity({}) == Loader::ResultStatus::Success);
}

TEST_CASE("NUP extracts a bare dump without a base wrapper", "[nup]") {
    TempDir t;
    const auto root = t.path / "Game";
    Put(root / "ExeFS/main", "main");
    Put(root / "ExeFS/main.npdm", Npdm(TitleId));
    Put(root / "RomFS/file", "rom");
    const auto archive = t.path / "Game.nup";
    REQUIRE(FileSys::Nup::PackDump(root, archive) == FileSys::Nup::PackResult::Success);

    const auto out = t.path / "Extracted";
    REQUIRE(FileSys::Nup::ExtractNup(archive, out) == FileSys::Nup::ExtractResult::Success);
    REQUIRE(SourceTree(out / "exefs") == SourceTree(root / "ExeFS"));
    REQUIRE(SourceTree(out / "romfs") == SourceTree(root / "RomFS"));
    REQUIRE_FALSE(fs::exists(out / "base"));
}

TEST_CASE("NUP extract refuses to overwrite", "[nup]") {
    TempDir t;
    const auto root = t.path / "Game";
    MakeDump(root);
    const auto archive = t.path / "Game.nup";
    REQUIRE(FileSys::Nup::PackDump(root, archive) == FileSys::Nup::PackResult::Success);

    const auto out = t.path / "Extracted";
    fs::create_directories(out);
    Put(out / "existing.txt", "x");
    std::string error;
    REQUIRE(FileSys::Nup::ExtractNup(archive, out, {}, nullptr, &error) ==
            FileSys::Nup::ExtractResult::IoError);
    REQUIRE(!error.empty());
}

TEST_CASE("NUP edits default-language metadata in place", "[nup]") {
    TempDir t;
    const auto root = t.path / "Game";
    MakeDump(root);
    const auto archive = t.path / "Game.nup";
    FileSys::Nup::PackOptions options;
    options.metadata.title_name = "Before";
    options.metadata.publisher = "Before Inc";
    options.metadata.display_version = "1.0.0";
    options.metadata.icon = {0xFF, 0xD8, 0xFF, 0xD9};
    REQUIRE(FileSys::Nup::PackDump(root, archive, options) == FileSys::Nup::PackResult::Success);

    const auto before = ReadAll(archive);
    FileSys::Nup::MetadataEdit edit;
    edit.title_name = "After";
    edit.publisher = "After Inc";
    edit.display_version = "2.0.0";
    edit.icon = std::vector<u8>{0x89, 0x50, 0x4E, 0x47};
    std::string error;
    REQUIRE(FileSys::Nup::EditNupMetadata(archive, edit, &error) ==
            FileSys::Nup::EditResult::Success);
    INFO(error);

    {
        // Windows cannot replace a file that is still open, so close the archive before editing.
        FileSys::RealVfsFilesystem real;
        FileSys::NupContainer nup{real.OpenFile(archive.string(), FileSys::OpenMode::Read)};
        REQUIRE(nup.GetStatus() == Loader::ResultStatus::Success);
        REQUIRE(nup.VerifyIntegrity({}) == Loader::ResultStatus::Success);
        REQUIRE(nup.GetPackages()[0].title_name == "After");
        REQUIRE(nup.GetPackages()[0].publisher == "After Inc");
        REQUIRE(nup.GetPackages()[0].display_version == "2.0.0");
        REQUIRE(nup.GetPackages()[0].icon == std::vector<u8>{0x89, 0x50, 0x4E, 0x47});
    }

    const auto probed = FileSys::Nup::ProbeNupMetadata(archive);
    REQUIRE(probed.title_name == "After");
    REQUIRE(probed.publisher == "After Inc");
    REQUIRE(probed.icon == std::vector<u8>{0x89, 0x50, 0x4E, 0x47});

    FileSys::Nup::MetadataEdit clear;
    clear.title_name = "";
    clear.icon = std::vector<u8>{};
    REQUIRE(FileSys::Nup::EditNupMetadata(archive, clear, &error) ==
            FileSys::Nup::EditResult::Success);
    INFO(error);
    FileSys::RealVfsFilesystem real2;
    FileSys::NupContainer cleared{real2.OpenFile(archive.string(), FileSys::OpenMode::Read)};
    REQUIRE(cleared.GetStatus() == Loader::ResultStatus::Success);
    REQUIRE(cleared.GetPackages()[0].title_name.empty());
    REQUIRE(cleared.GetPackages()[0].icon.empty());
    REQUIRE(cleared.VerifyIntegrity({}) == Loader::ResultStatus::Success);
    REQUIRE(ReadAll(archive) != before);

    FileSys::Nup::MetadataEdit noop;
    REQUIRE(FileSys::Nup::EditNupMetadata(archive, noop, &error) ==
            FileSys::Nup::EditResult::NoChange);
}

TEST_CASE("NUP extract refuses a non-empty directory without touching it", "[nup]") {
    TempDir t;
    const auto root = t.path / "Game";
    MakeDump(root);
    const auto archive = t.path / "Game.nup";
    REQUIRE(FileSys::Nup::PackDump(root, archive) == FileSys::Nup::PackResult::Success);

    const auto out = t.path / "Occupied";
    fs::create_directories(out);
    Put(out / "keep.txt", "precious");
    Put(out / "sub" / "keep2.txt", "precious");
    std::string error;
    REQUIRE(FileSys::Nup::ExtractNup(archive, out, {}, nullptr, &error) ==
            FileSys::Nup::ExtractResult::IoError);
    REQUIRE(!error.empty());
    REQUIRE(ReadAll(out / "keep.txt") == "precious");
    REQUIRE(ReadAll(out / "sub" / "keep2.txt") == "precious");
    REQUIRE_FALSE(fs::exists(out / "base"));
}

TEST_CASE("NUP extract removes output it created when it fails", "[nup]") {
    TempDir t;
    Put(t.path / "not-a-nup.bin", "junk");
    const auto out = t.path / "Created";
    std::string error;
    REQUIRE(FileSys::Nup::ExtractNup(t.path / "not-a-nup.bin", out, {}, nullptr, &error) ==
            FileSys::Nup::ExtractResult::InvalidSource);
    REQUIRE(!error.empty());
    REQUIRE_FALSE(fs::exists(out));

    const auto preexisting = t.path / "Preexisting";
    fs::create_directories(preexisting);
    REQUIRE(FileSys::Nup::ExtractNup(t.path / "not-a-nup.bin", preexisting, {}, nullptr,
                                     &error) == FileSys::Nup::ExtractResult::InvalidSource);
    REQUIRE(fs::exists(preexisting));
    REQUIRE(fs::is_empty(preexisting));
}

TEST_CASE("NUP edit propagates display version to the newest update", "[nup]") {
    TempDir t;
    const auto root = t.path / "Game";
    MakeDump(root);
    const auto archive = t.path / "Game.nup";
    REQUIRE(FileSys::Nup::PackDump(root, archive) == FileSys::Nup::PackResult::Success);

    FileSys::RealVfsFilesystem real;
    {
        FileSys::NupContainer before{real.OpenFile(archive.string(), FileSys::OpenMode::Read)};
        REQUIRE(before.GetStatus() == Loader::ResultStatus::Success);
        REQUIRE(before.GetPackages()[1].display_version == "1.1.0");
    }

    FileSys::Nup::MetadataEdit edit;
    edit.display_version = "7.7.7";
    std::string error;
    REQUIRE(FileSys::Nup::EditNupMetadata(archive, edit, &error) ==
            FileSys::Nup::EditResult::Success);
    INFO(error);

    FileSys::RealVfsFilesystem real2;
    FileSys::NupContainer nup{real2.OpenFile(archive.string(), FileSys::OpenMode::Read)};
    REQUIRE(nup.GetStatus() == Loader::ResultStatus::Success);
    REQUIRE(nup.VerifyIntegrity({}) == Loader::ResultStatus::Success);
    REQUIRE(nup.GetPackages()[0].display_version == "7.7.7");
    REQUIRE(nup.GetPackages()[2].display_version == "7.7.7");
    REQUIRE(nup.GetPackages()[1].display_version == "1.1.0");

    const auto probed = FileSys::Nup::ProbeNupMetadata(archive);
    REQUIRE(probed.display_version == "7.7.7");

    REQUIRE(FileSys::Nup::EditNupMetadata(archive, edit, &error) ==
            FileSys::Nup::EditResult::NoChange);
}

TEST_CASE("NUP loader exposes title and publisher through control data", "[nup]") {
    TempDir t;
    const auto root = t.path / "Game";
    MakeDump(root);
    const auto archive = t.path / "Game.nup";
    FileSys::Nup::PackOptions options;
    options.metadata.title_name = "Packed";
    options.metadata.publisher = "Packed Inc";
    REQUIRE(FileSys::Nup::PackDump(root, archive, options) == FileSys::Nup::PackResult::Success);

    const auto check = [&](const std::string& title, const std::string& publisher) {
        FileSys::RealVfsFilesystem real;
        Loader::AppLoader_NUP loader{real.OpenFile(archive.string(), FileSys::OpenMode::Read)};
        FileSys::NACP control;
        REQUIRE(loader.ReadControlData(control) == Loader::ResultStatus::Success);
        REQUIRE(control.GetApplicationName() == title);
        REQUIRE(control.GetDeveloperName() == publisher);
    };
    check("Packed", "Packed Inc");

    FileSys::Nup::MetadataEdit edit;
    edit.title_name = "Edited";
    edit.publisher = "Edited Inc";
    std::string error;
    REQUIRE(FileSys::Nup::EditNupMetadata(archive, edit, &error) ==
            FileSys::Nup::EditResult::Success);
    INFO(error);
    check("Edited", "Edited Inc");
}

TEST_CASE("NUP edit applies name/icon/version to a metadata-less dump", "[nup]") {
    TempDir t;
    const auto root = t.path / "Game";
    MakeDump(root);
    const auto archive = t.path / "Game.nup";
    // No metadata overrides: base has no title, icon or publisher, like a bare dump.
    REQUIRE(FileSys::Nup::PackDump(root, archive) == FileSys::Nup::PackResult::Success);
    {
        FileSys::RealVfsFilesystem real;
        FileSys::NupContainer packed{real.OpenFile(archive.string(), FileSys::OpenMode::Read)};
        REQUIRE(packed.GetStatus() == Loader::ResultStatus::Success);
        REQUIRE(packed.GetPackages()[0].title_name.empty());
        REQUIRE(packed.GetPackages()[0].icon.empty());
    }

    FileSys::Nup::MetadataEdit edit;
    edit.title_name = "Hyrule Warriors: Age of Imprisonment";
    edit.display_version = "1.0.3";
    edit.publisher = "Nintendo";
    edit.icon = std::vector<u8>{0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A};
    std::string error;
    REQUIRE(FileSys::Nup::EditNupMetadata(archive, edit, &error) ==
            FileSys::Nup::EditResult::Success);
    INFO(error);

    FileSys::RealVfsFilesystem real;
    Loader::AppLoader_NUP loader{real.OpenFile(archive.string(), FileSys::OpenMode::Read)};
    std::string title;
    REQUIRE(loader.ReadTitle(title) == Loader::ResultStatus::Success);
    REQUIRE(title == "Hyrule Warriors: Age of Imprisonment");
    std::vector<u8> icon;
    REQUIRE(loader.ReadIcon(icon) == Loader::ResultStatus::Success);
    REQUIRE(icon == std::vector<u8>{0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A});
    FileSys::NACP control;
    REQUIRE(loader.ReadControlData(control) == Loader::ResultStatus::Success);
    REQUIRE(control.GetApplicationName() == "Hyrule Warriors: Age of Imprisonment");
    REQUIRE(control.GetDeveloperName() == "Nintendo");
    std::string version;
    REQUIRE(loader.ReadDisplayVersion(version) == Loader::ResultStatus::Success);
    REQUIRE(version == "1.0.3");
}

TEST_CASE("NUP edits localized titles and keeps the rest", "[nup]") {
    TempDir t;
    const auto root = t.path / "Game";
    MakeDump(root);
    const auto archive = t.path / "Game.nup";
    FileSys::Nup::PackOptions options;
    options.metadata.title_name = "Default";
    options.metadata.icon = {0xFF, 0xD8, 0xFF, 0xD9};
    REQUIRE(FileSys::Nup::PackDump(root, archive, options) == FileSys::Nup::PackResult::Success);

    FileSys::Nup::MetadataEdit edit;
    edit.localized_titles = std::vector<std::pair<std::string, std::string>>{
        {"de", "Standard"}, {"ja", "デフォルト"}, {"pt-br", "Padrão"}};
    std::string error;
    REQUIRE(FileSys::Nup::EditNupMetadata(archive, edit, &error) ==
            FileSys::Nup::EditResult::Success);
    INFO(error);

    FileSys::RealVfsFilesystem real;
    {
        FileSys::NupContainer nup{real.OpenFile(archive.string(), FileSys::OpenMode::Read)};
        REQUIRE(nup.GetStatus() == Loader::ResultStatus::Success);
        REQUIRE(nup.VerifyIntegrity({}) == Loader::ResultStatus::Success);
        REQUIRE(nup.GetPackages()[0].title_name == "Default");
        REQUIRE(nup.GetPackages()[0].icon == std::vector<u8>{0xFF, 0xD8, 0xFF, 0xD9});
        REQUIRE(nup.GetPackages()[0].localized_titles == edit.localized_titles.value());
    }
    REQUIRE(FileSys::Nup::ProbeNupMetadata(archive).localized_titles ==
            edit.localized_titles.value());

    // Editing only the default name leaves the localized titles alone; an empty list clears them.
    FileSys::Nup::MetadataEdit rename;
    rename.title_name = "Renamed";
    REQUIRE(FileSys::Nup::EditNupMetadata(archive, rename, &error) ==
            FileSys::Nup::EditResult::Success);
    REQUIRE(FileSys::Nup::ProbeNupMetadata(archive).localized_titles ==
            edit.localized_titles.value());

    FileSys::Nup::MetadataEdit clear;
    clear.localized_titles = std::vector<std::pair<std::string, std::string>>{};
    REQUIRE(FileSys::Nup::EditNupMetadata(archive, clear, &error) ==
            FileSys::Nup::EditResult::Success);
    FileSys::NupContainer nup{real.OpenFile(archive.string(), FileSys::OpenMode::Read)};
    REQUIRE(nup.GetPackages()[0].localized_titles.empty());
    REQUIRE(nup.GetPackages()[0].title_name == "Renamed");
}

TEST_CASE("NUP UpdateMetadata updates title name and icon in metadata", "[nup]") {
    TempDir t;
    const auto root = t.path / "Game";
    MakeDump(root);
    const auto archive = t.path / "Game.nup";
    REQUIRE(FileSys::Nup::PackDump(root, archive) == FileSys::Nup::PackResult::Success);

    const std::vector<u8> fake_icon{0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A};
    std::string error;
    REQUIRE(FileSys::Nup::UpdateMetadata(
                archive, {.title_name = std::string{"Mario Kart World"}, .icon = fake_icon},
                &error) == FileSys::Nup::PackResult::Success);
    INFO(error);
    REQUIRE_FALSE(fs::exists(archive.string() + ".meta.part"));

    FileSys::RealVfsFilesystem real;
    NupContainer nup{real.OpenFile(archive.string(), FileSys::OpenMode::Read)};
    REQUIRE(nup.GetStatus() == Loader::ResultStatus::Success);
    REQUIRE(nup.VerifyIntegrity({}) == Loader::ResultStatus::Success);
    REQUIRE(nup.GetPackages()[0].title_name == "Mario Kart World");
    REQUIRE(nup.GetPackages()[0].icon == fake_icon);
    REQUIRE(PackedTree(nup.GetRomFSDir(0)) == SourceTree(root / "Base/RomFS"));
}

TEST_CASE("NUP loader selects base metadata field by field with an empty base ExeFS",
          "[nup][loader-metadata]") {
    TempDir t;
    auto base_title = LoaderTlv(5, "Custom base title");
    auto base_localized = LoaderTlv(9, LoaderLocalized("nl", "Basistitel"));
    auto base_source = LoaderTlv(8, "Base dump");
    auto base_publisher = LoaderTlv(6, "Base publisher");
    auto base_icon = LoaderTlv(3, "base icon");
    auto update_title = LoaderTlv(5, "Update title");
    std::string expected_title = "Custom base title";
    std::string expected_localized = "Basistitel";
    std::string expected_publisher = "Base publisher";
    std::string expected_icon = "base icon";

    SECTION("populated base fields override update metadata") {}
    SECTION("missing base default title falls back independently") {
        base_title.clear();
        expected_title = "Update title";
    }
    SECTION("missing base localized titles fall back independently") {
        base_localized.clear();
        expected_localized = "Updatetitel";
    }
    SECTION("missing base publisher falls back independently") {
        base_publisher.clear();
        expected_publisher = "Update publisher";
    }
    SECTION("missing base icon set falls back independently") {
        base_icon.clear();
        expected_icon = "update icon";
    }
    SECTION("base source dump supplies the title when default titles are absent") {
        base_title.clear();
        update_title.clear();
        expected_title = "Base dump";
    }
    SECTION("missing base source dump falls back independently") {
        base_title.clear();
        update_title.clear();
        base_source.clear();
        expected_title = "Update dump";
    }

    const auto base = base_title + base_localized + base_source + base_publisher + base_icon +
                      LoaderTlv(4, "9.0.0");
    const auto update = update_title +
                        LoaderTlv(9, LoaderLocalized("nl", "Updatetitel") +
                                         LoaderLocalized("de", "Update-Titel")) +
                        LoaderTlv(8, "Update dump") + LoaderTlv(6, "Update publisher") +
                        LoaderTlv(3, "update icon") + LoaderTlv(4, "1.2.3");
    Loader::AppLoader_NUP loader{LoaderMetadataFixture(t.path, {base, update})};
    std::string title;
    REQUIRE(loader.ReadTitle(title) == Loader::ResultStatus::Success);
    REQUIRE(title == expected_title);
    std::vector<u8> icon;
    REQUIRE(loader.ReadIcon(icon) == Loader::ResultStatus::Success);
    REQUIRE(std::string(icon.begin(), icon.end()) == expected_icon);

    FileSys::NACP control;
    REQUIRE(loader.ReadControlData(control) == Loader::ResultStatus::Success);
    REQUIRE(control.language_entries[0].GetApplicationName() == expected_title);
    REQUIRE(control.language_entries[8].GetApplicationName() == expected_localized);
    REQUIRE(control.language_entries[4].GetApplicationName() ==
            (base_localized.empty() ? "Update-Titel" : ""));
    for (const auto& entry : control.language_entries) {
        REQUIRE(entry.GetDeveloperName() == expected_publisher);
    }
    REQUIRE(control.GetVersionString() == "1.2.3");
    REQUIRE(control.raw.save_data_owner_id == TitleId);
    u64 program_id{};
    REQUIRE(loader.ReadProgramId(program_id) == Loader::ResultStatus::Success);
    REQUIRE(program_id == TitleId);
}

TEST_CASE("NUP loader selects default and localized icons from one package",
          "[nup][loader-metadata]") {
    TempDir t;
    auto base_default = LoaderTlv(3, "base default");
    auto base_localized = LoaderTlv(10, LoaderLocalized("nl", "base Dutch") +
                                          LoaderLocalized("en-us", "base English"));
    auto update_default = LoaderTlv(3, "update default");
    const auto update_localized = LoaderTlv(10, LoaderLocalized("nl", "update Dutch") +
                                                  LoaderLocalized("en-us", "update English"));
    std::string expected_icon = "base default";

    SECTION("base default icon takes precedence over localized icons") {}
    SECTION("base en-us icon takes precedence over the first localized icon and update default") {
        base_default.clear();
        expected_icon = "base English";
    }
    SECTION("base first localized icon is used without en-us rather than update default") {
        base_default.clear();
        base_localized = LoaderTlv(10, LoaderLocalized("nl", "base Dutch") +
                                          LoaderLocalized("de", "base German"));
        expected_icon = "base Dutch";
    }
    SECTION("empty base icon set falls back to update default") {
        base_default.clear();
        base_localized.clear();
        expected_icon = "update default";
    }
    SECTION("empty base icon set falls back to update localized icons") {
        base_default.clear();
        base_localized.clear();
        update_default.clear();
        expected_icon = "update English";
    }

    Loader::AppLoader_NUP loader{LoaderMetadataFixture(
        t.path, {base_default + base_localized, update_default + update_localized})};
    std::vector<u8> icon;
    REQUIRE(loader.ReadIcon(icon) == Loader::ResultStatus::Success);
    REQUIRE(std::string(icon.begin(), icon.end()) == expected_icon);
}

TEST_CASE("NUP loader leaves standalone update metadata unchanged", "[nup][loader-metadata]") {
    TempDir t;
    const auto metadata = LoaderTlv(5, "Standalone title") + LoaderTlv(8, "Standalone dump") +
                          LoaderTlv(6, "Standalone publisher") + LoaderTlv(4, "2.3.4") +
                          LoaderTlv(9, LoaderLocalized("nl", "Zelfstandige titel")) +
                          LoaderTlv(3, "standalone default") +
                          LoaderTlv(10, LoaderLocalized("en-us", "standalone localized"));
    Loader::AppLoader_NUP loader{LoaderMetadataFixture(t.path, {metadata})};
    std::string title;
    REQUIRE(loader.ReadTitle(title) == Loader::ResultStatus::Success);
    REQUIRE(title == "Standalone title");
    std::vector<u8> icon;
    REQUIRE(loader.ReadIcon(icon) == Loader::ResultStatus::Success);
    REQUIRE(std::string(icon.begin(), icon.end()) == "standalone default");
    FileSys::NACP control;
    REQUIRE(loader.ReadControlData(control) == Loader::ResultStatus::Success);
    REQUIRE(control.language_entries[0].GetApplicationName() == "Standalone title");
    REQUIRE(control.language_entries[8].GetApplicationName() == "Zelfstandige titel");
    REQUIRE(control.GetDeveloperName() == "Standalone publisher");
    REQUIRE(control.GetVersionString() == "2.3.4");
    u64 program_id{};
    REQUIRE(loader.ReadProgramId(program_id) == Loader::ResultStatus::Success);
    REQUIRE(program_id == TitleId);
}

TEST_CASE("A missing DLC base uses only unambiguous carried IDs from the caller's family",
          "[nup][loader-addons]") {
    constexpr u64 program = 0x040074A01BF12000;
    constexpr std::array ids{program + 0x3001, program + 0x1001, program + 0x1002};
    CHECK(FileSys::ResolveAOCBaseTitleID(program, 0, ids) == program + 0x1000);
    CHECK(FileSys::ResolveAOCBaseTitleID(program, program + 0x1800, ids) == program + 0x1800);
    CHECK(FileSys::ResolveAOCBaseTitleID(program, 0, {}) == program + 0x1000);
    constexpr std::array other_namespace{program + 1};
    CHECK(FileSys::ResolveAOCBaseTitleID(program, 0, other_namespace) == program);
    constexpr std::array mixed{program + 1, program + 0x1001};
    CHECK(FileSys::ResolveAOCBaseTitleID(program, 0, mixed) == program + 0x1000);
}

TEST_CASE("NUP loader serves the newest carried add-on and rejects foreign titles",
          "[nup][loader-addons]") {
    TempDir t;
    const auto root = t.path / "Game";
    MakeDump(root);
    Put(root / "dlc/0400ABCD00011001/7/romfs/addon.bin", "newer addon");
    Put(root / "dlc/0400ABCD00022001/0/romfs/foreign.bin", "foreign");
    const auto archive = t.path / "Game.nup";
    REQUIRE(FileSys::Nup::PackDump(root, archive) == FileSys::Nup::PackResult::Success);

    FileSys::RealVfsFilesystem real;
    Loader::AppLoader_NUP loader{real.OpenFile(archive.string(), FileSys::OpenMode::Read)};
    std::vector<u64> ids;
    REQUIRE(loader.ReadAddOnTitleIds(ids) == Loader::ResultStatus::Success);
    REQUIRE(ids == std::vector<u64>{TitleId + 0x1001});

    FileSys::NACP control;
    REQUIRE(loader.ReadControlData(control) == Loader::ResultStatus::Success);
    REQUIRE(control.GetDLCBaseTitleId() == TitleId + 0x1000);
    FileSys::VirtualFile romfs;
    REQUIRE(loader.ReadAddOnRomFS(control.GetDLCBaseTitleId() + 1, romfs) ==
            Loader::ResultStatus::Success);
    const auto tree = FileSys::ExtractRomFS(romfs);
    REQUIRE(tree != nullptr);
    REQUIRE(Read(tree->GetFile("addon.bin")) == "newer addon");
    FileSys::VirtualFile cached;
    REQUIRE(loader.ReadAddOnRomFS(TitleId + 0x1001, cached) == Loader::ResultStatus::Success);
    CHECK(cached == romfs);

    FileSys::VirtualFile missing;
    CHECK(loader.ReadAddOnRomFS(TitleId + 0x1002, missing) == Loader::ResultStatus::ErrorNoRomFS);
    CHECK(missing == nullptr);
    CHECK(loader.ReadAddOnRomFS(TitleId + 0x12001, missing) ==
          Loader::ResultStatus::ErrorNoRomFS);

    const auto previous = Settings::values.disabled_addons;
    Settings::values.disabled_addons[TitleId] = {"DLC"};
    CHECK(loader.ReadAddOnRomFS(TitleId + 0x1001, missing) == Loader::ResultStatus::ErrorNoRomFS);
    Settings::values.disabled_addons = previous;
}

TEST_CASE("NUP update disable keys select the base program and RomFS", "[nup][loader-addons]") {
    TempDir t;
    const auto root = t.path / "Game";
    MakeDump(root);
    const auto archive = t.path / "Game.nup";
    REQUIRE(FileSys::Nup::PackDump(root, archive) == FileSys::Nup::PackResult::Success);
    FileSys::RealVfsFilesystem real;
    const auto open = [&] {
        return Loader::AppLoader_NUP{real.OpenFile(archive.string(), FileSys::OpenMode::Read)};
    };
    const auto previous = Settings::values.disabled_addons;
    bool expect_update = false;
    SECTION("plain Update key") {
        Settings::values.disabled_addons[TitleId] = {"Update"};
    }
    SECTION("versioned Update key") {
        Settings::values.disabled_addons[TitleId] = {"Update@131072"};
        expect_update = true;
    }
    auto loader = open();
    const auto patches = loader.GetCarriedPatches();
    REQUIRE(patches.size() == 2);
    CHECK(patches[0].name == "Update");
    CHECK(patches[0].enabled == expect_update);
    CHECK(patches[0].source == FileSys::PatchSource::Packed);
    CHECK(patches[1].name == "DLC");
    CHECK(patches[1].enabled);
    std::string version;
    REQUIRE(loader.ReadDisplayVersion(version) == Loader::ResultStatus::Success);
    CHECK(version == (expect_update ? "1.1.0" : "1.0.0"));
    FileSys::VirtualFile romfs;
    REQUIRE(loader.ReadRomFS(romfs) == Loader::ResultStatus::Success);
    const auto tree = PackedTree(FileSys::ExtractRomFS(romfs));
    if (!expect_update) {
        CHECK(tree == SourceTree(root / "Base/RomFS"));
    } else {
        CHECK(tree.contains("Zeta/a"));
        CHECK(tree.contains("alpha"));
        CHECK(tree.contains("shared.bin"));
    }
    Settings::values.disabled_addons = previous;
}

TEST_CASE("NUP update-only file uses a matching sibling base without borrowing another game",
          "[nup][loader-addons]") {
    TempDir t;
    constexpr u64 OtherTitle = 0x0400ABCD00020000ULL;
    Put(t.path / "Other/ExeFS/main", "other main");
    Put(t.path / "Other/ExeFS/main.npdm", Npdm(OtherTitle));
    Put(t.path / "Other/RomFS/other.bin", "other");
    Put(t.path / "Base/ExeFS/main", "base main");
    Put(t.path / "Base/ExeFS/main.npdm", Npdm(TitleId));
    Put(t.path / "Base/RomFS/base.bin", "base");
    Put(t.path / "Base/RomFS/shared.bin", "old");
    Put(t.path / "Update/updates/65536/exefs/main", "update main");
    Put(t.path / "Update/updates/65536/exefs/main.npdm", Npdm(TitleId));
    Put(t.path / "Update/updates/65536/romfs/shared.bin", "new");
    const auto out = t.path / "out";
    fs::create_directories(out);
    REQUIRE(FileSys::Nup::PackDump(t.path / "Other", out / "A Other.NUP") ==
            FileSys::Nup::PackResult::Success);
    REQUIRE(FileSys::Nup::PackDump(t.path / "Base", out / "Base.nup") ==
            FileSys::Nup::PackResult::Success);
    REQUIRE(FileSys::Nup::PackDump(t.path / "Update", out / "Update.nup") ==
            FileSys::Nup::PackResult::Success);
    FileSys::RealVfsFilesystem real;
    Loader::AppLoader_NUP loader{real.OpenFile((out / "Update.nup").string(),
                                               FileSys::OpenMode::Read)};
    CHECK(loader.IsUpdateOnly());
    u64 program_id{};
    REQUIRE(loader.ReadProgramId(program_id) == Loader::ResultStatus::Success);
    CHECK(program_id == TitleId);
    FileSys::VirtualFile romfs;
    REQUIRE(loader.ReadRomFS(romfs) == Loader::ResultStatus::Success);
    CHECK(PackedTree(FileSys::ExtractRomFS(romfs)) ==
          std::map<std::string, std::string>{{"base.bin", "base"}, {"shared.bin", "new"}});
    CHECK(loader.GetCarriedPatches().empty());

    const auto alone = t.path / "alone";
    fs::create_directories(alone);
    fs::copy_file(out / "A Other.NUP", alone / "A Other.NUP");
    fs::copy_file(out / "Update.nup", alone / "Update.nup");
    Loader::AppLoader_NUP standalone{
        real.OpenFile((alone / "Update.nup").string(), FileSys::OpenMode::Read)};
    REQUIRE(standalone.ReadProgramId(program_id) == Loader::ResultStatus::Success);
    CHECK(program_id == TitleId);
    FileSys::VirtualFile alone_romfs;
    REQUIRE(standalone.ReadRomFS(alone_romfs) == Loader::ResultStatus::Success);
    CHECK(PackedTree(FileSys::ExtractRomFS(alone_romfs)) ==
          std::map<std::string, std::string>{{"shared.bin", "new"}});
}

TEST_CASE("Jamboree Edition starts its pipe launcher and follows ExecuteProgram",
          "[nup][boot-inputs][jamboree]") {
    constexpr u64 LauncherId = 0x0100965017338000ULL;
    constexpr u64 TvId = 0x0400965017338001ULL;
    auto build = Common::HexStringToArray<16>("a48358d03301b958fbf997bf3cb2dc86");
    bool tv_first = false;
    bool launch_tv = false;
    bool tv_update = false;
    bool launcher_romfs = true;
    u64 launcher_package_id = LauncherId;
    u64 launcher_npdm_id = LauncherId;
    Service::AM::FrontendAppletParameters params{};
    params.launch_type = Service::AM::LaunchType::ApplicationInitiated;
    SECTION("Open File without an icon") {}
    SECTION("Library entry with TV first") {
        tv_first = true;
        params.program_id = TvId;
    }
    SECTION("Enter TV") {
        params.program_id = LauncherId;
        params.program_index = 1;
        launch_tv = true;
    }
    SECTION("Return to the launcher") {
        params.program_id = TvId;
        params.previous_program_index = 1;
    }
    SECTION("Retail 2.3.0 has no launcher") {
        build = Common::HexStringToArray<16>("d70ce1726c979e45ed4200e9c2b23b2a");
        launch_tv = true;
    }
    SECTION("No launcher data") {
        launcher_romfs = false;
        launch_tv = true;
    }
    SECTION("No matching program 0 package") {
        tv_first = true;
        launcher_package_id += 0x2000;
        launch_tv = true;
    }
    SECTION("Mismatched launcher NPDM") {
        launcher_npdm_id += 0x2000;
        launch_tv = true;
    }
    SECTION("TV update does not replace launcher data") {
        tv_update = true;
    }
    SECTION("Enter updated TV") {
        tv_update = true;
        params.program_id = LauncherId;
        params.program_index = 1;
        launch_tv = true;
    }
    TempDir t;
    const auto root = t.path / "dump";
    std::string main(0x100, '\0');
    main.replace(0, 4, "NSO0");
    std::copy(build.begin(), build.end(), main.begin() + 0x40);
    Put(root / "base/exefs/main", main);
    Put(root / "base/exefs/main.npdm", BootNpdm(launcher_npdm_id, false));
    if (launcher_romfs) {
        Put(root / "base/romfs/data", "launcher");
    }
    main[0x40] = 'T';
    Put(root / "updates/65536/exefs/main", main);
    Put(root / "updates/65536/exefs/main.npdm", BootNpdm(TvId, true));
    Put(root / "updates/65536/romfs/data", "tv");
    if (tv_update) {
        main[0x40] = 'U';
        Put(root / "updates/131072/exefs/main", main);
        Put(root / "updates/131072/exefs/main.npdm", BootNpdm(TvId, true));
        Put(root / "updates/131072/romfs/data", "updated");
    }
    const auto archive = t.path / "edition.nup";
    REQUIRE(FileSys::Nup::PackDump(root, archive) == FileSys::Nup::PackResult::Success);
    const auto file = PatchArchive(ReadAll(archive), [&](std::string& bytes, u64 toc) {
        const auto first = toc + 0x30;
        const auto second = first + 0x40;
        SetLe(bytes, first, launcher_package_id, 8);
        SetLe(bytes, second, TvId, 8);
        SetLe(bytes, second + 0x14, 0, 4);
        bytes[second + 0x18] = 0;
        if (tv_update) {
            SetLe(bytes, second + 0x40, TvId, 8);
        }
        if (tv_first) {
            bytes.replace(first, 0x80, bytes.substr(second, 0x40) + bytes.substr(first, 0x40));
        }
    });
    Put(archive, Read(file));
    ScopedSystemTestContext context;
    Core::System system;
    system.SetFilesystem(std::make_shared<FileSys::RealVfsFilesystem>());
    system.SetContentProvider(std::make_unique<FileSys::ContentProviderUnion>());
    const auto entry = Loader::GetLoader(system, file);
    REQUIRE(entry);
    u64 id{};
    REQUIRE(entry->ReadProgramId(id) == Loader::ResultStatus::Success);
    CHECK(id == TvId);
    CHECK(entry->ReadSwitch2ProgramId(id) == TvId);
    CHECK(Loader::FindSwitch2Program(file, id, 0) == TvId);
    Loader::AppLoader_NUP boot{file, params.program_index};
    REQUIRE(boot.ReadProgramId(id) == Loader::ResultStatus::Success);
    CHECK(id == (launch_tv ? TvId : LauncherId));
    const auto save = FileSys::SaveDataFactory::GetFullPath(
        id, std::make_shared<FileSys::VectorVfsDirectory>(), FileSys::SaveDataSpaceId::User,
        FileSys::SaveDataType::Account, 0, {}, 0);
    CHECK(save.ends_with(launch_tv ? "/0400965017338001" : "/0100965017338000"));
    std::array<u8, 0x20> loaded_build{};
    REQUIRE(boot.ReadMainBuildId(system, loaded_build) == Loader::ResultStatus::Success);
    CHECK(loaded_build.front() == (launch_tv ? (tv_update ? 'U' : 'T') : build.front()));
    FileSys::VirtualFile romfs;
    REQUIRE(boot.ReadRomFS(romfs) == Loader::ResultStatus::Success);
    const auto tree = FileSys::ExtractRomFS(romfs);
    REQUIRE(tree);
    REQUIRE(tree->GetFile("data"));
    const auto expected = launch_tv ? (tv_update ? "updated" : "tv") : "launcher";
    CHECK(Read(tree->GetFile("data")) == expected);

    struct TestWindow final : Core::Frontend::EmuWindow {
        std::unique_ptr<Core::Frontend::GraphicsContext> CreateSharedContext() const override {
            FAIL("Allocation failure must not initialize the renderer");
            return {};
        }
        bool IsShown() const override {
            return false;
        }
    } window;
    const bool previous_switch2 = Settings::CurrentProgramIsSwitch2();
    const auto previous_frequency = Common::g_wall_clock.GetGuestCNTFRQ();
    const auto previous_global = Settings::values.memory_layout_mode.UsingGlobal();
    SCOPE_EXIT {
        Settings::SetCurrentProgramIsSwitch2(previous_switch2);
        Common::g_wall_clock.SetGuestCNTFRQ(previous_frequency);
        Settings::values.memory_layout_mode.SetGlobal(previous_global);
        Kernel::KSystemControl::SetApplicationProgramId(0);
    };
    Settings::values.memory_layout_mode.SetGlobal(false);
    Common::HostMemoryTestAccess allocations;
    REQUIRE(system.Load(window, Common::FS::PathToUTF8String(archive), params) ==
            Core::SystemResultStatus::ErrorMemoryAllocation);
    CHECK(Settings::CurrentProgramIsSwitch2() == launch_tv);
    CHECK(Common::g_wall_clock.GetGuestCNTFRQ() ==
          (launch_tv ? Common::WallClock::Switch2CNTFRQ : Common::WallClock::CNTFRQ));
}

TEST_CASE("NUP metadata edit follows the update Add-Ons leave on", "[nup][metadata]") {
    TempDir t;
    const auto root = t.path / "Game";
    MakeDump(root);
    const auto archive = t.path / "Game.nup";
    REQUIRE(FileSys::Nup::PackDump(root, archive) == FileSys::Nup::PackResult::Success);

    const auto previous_disabled = Settings::values.disabled_addons;
    SCOPE_EXIT { Settings::values.disabled_addons = previous_disabled; };
    Settings::values.disabled_addons.erase(TitleId);

    const auto loader_version = [](const fs::path& path) {
        FileSys::RealVfsFilesystem real;
        Loader::AppLoader_NUP loader{real.OpenFile(path.string(), FileSys::OpenMode::Read)};
        std::string version;
        REQUIRE(loader.ReadDisplayVersion(version) == Loader::ResultStatus::Success);
        return version;
    };
    const auto package_version = [](const fs::path& path, std::size_t index) {
        FileSys::RealVfsFilesystem real;
        FileSys::NupContainer nup{real.OpenFile(path.string(), FileSys::OpenMode::Read)};
        REQUIRE(nup.GetStatus() == Loader::ResultStatus::Success);
        return nup.GetPackages()[index].DisplayVersion();
    };

    SECTION("newest update switched off") {
        Settings::values.disabled_addons[TitleId] = {"Update@131072"};
        REQUIRE(loader_version(archive) == "1.1.0");
        REQUIRE(FileSys::Nup::ProbeNupMetadata(archive).display_version == "1.1.0");

        FileSys::Nup::MetadataEdit edit;
        edit.display_version = "7.7.7";
        std::string error;
        REQUIRE(FileSys::Nup::EditNupMetadata(archive, edit, &error) ==
                FileSys::Nup::EditResult::Success);
        INFO(error);
        REQUIRE(FileSys::Nup::ProbeNupMetadata(archive).display_version == "7.7.7");
        REQUIRE(loader_version(archive) == "7.7.7");
        CHECK(package_version(archive, 0) == "7.7.7");
        CHECK(package_version(archive, 1) == "7.7.7");
        CHECK(package_version(archive, 2) == "2.0.0");
    }

    SECTION("all updates switched off") {
        Settings::values.disabled_addons[TitleId] = {"Update"};
        REQUIRE(loader_version(archive) == "1.0.0");
        REQUIRE(FileSys::Nup::ProbeNupMetadata(archive).display_version == "1.0.0");

        FileSys::Nup::MetadataEdit same;
        same.display_version = "1.0.0";
        std::string error;
        REQUIRE(FileSys::Nup::EditNupMetadata(archive, same, &error) ==
                FileSys::Nup::EditResult::NoChange);

        FileSys::Nup::MetadataEdit edit;
        edit.display_version = "8.8.8";
        REQUIRE(FileSys::Nup::EditNupMetadata(archive, edit, &error) ==
                FileSys::Nup::EditResult::Success);
        INFO(error);
        REQUIRE(FileSys::Nup::ProbeNupMetadata(archive).display_version == "8.8.8");
        REQUIRE(loader_version(archive) == "8.8.8");
        CHECK(package_version(archive, 0) == "8.8.8");
        CHECK(package_version(archive, 1) == "1.1.0");
        CHECK(package_version(archive, 2) == "2.0.0");
    }

    SECTION("no updates bundled") {
        fs::remove_all(root / "updates");
        fs::remove_all(root / "dlc");
        const auto single = t.path / "Single.nup";
        REQUIRE(FileSys::Nup::PackDump(root, single) == FileSys::Nup::PackResult::Success);
        REQUIRE(loader_version(single) == "1.0.0");
        REQUIRE(FileSys::Nup::ProbeNupMetadata(single).display_version == "1.0.0");

        FileSys::Nup::MetadataEdit edit;
        edit.display_version = "9.9.9";
        std::string error;
        REQUIRE(FileSys::Nup::EditNupMetadata(single, edit, &error) ==
                FileSys::Nup::EditResult::Success);
        INFO(error);
        REQUIRE(FileSys::Nup::ProbeNupMetadata(single).display_version == "9.9.9");
        REQUIRE(loader_version(single) == "9.9.9");
    }

    SECTION("standalone updates ignore add-on settings") {
        fs::remove_all(root / "Base");
        fs::remove_all(root / "base");
        fs::remove_all(root / "updates/131072");
        const auto standalone = t.path / "Standalone.nup";
        REQUIRE(FileSys::Nup::PackDump(root, standalone) == FileSys::Nup::PackResult::Success);
        Settings::values.disabled_addons[TitleId] = {"Update"};
        REQUIRE(loader_version(standalone) == "1.1.0");
        REQUIRE(FileSys::Nup::ProbeNupMetadata(standalone).display_version == "1.1.0");

        FileSys::Nup::MetadataEdit edit;
        edit.display_version = "6.6.6";
        std::string error;
        REQUIRE(FileSys::Nup::EditNupMetadata(standalone, edit, &error) ==
                FileSys::Nup::EditResult::Success);
        INFO(error);
        REQUIRE(FileSys::Nup::ProbeNupMetadata(standalone).display_version == "6.6.6");
        REQUIRE(loader_version(standalone) == "6.6.6");
    }
}

TEST_CASE("Jamboree Edition with one base and a TV update starts its pipe launcher",
          "[nup][boot-inputs][jamboree]") {
    constexpr u64 LauncherId = 0x0100965017338000ULL;
    constexpr u64 TvId = 0x0400965017338001ULL;
    auto build = Common::HexStringToArray<16>("a48358d03301b958fbf997bf3cb2dc86");
    bool launch_tv = false;
    bool tv_update = false;
    bool launcher_romfs = true;
    bool corrupt_launcher_npdm = false;
    u64 launcher_package_id = LauncherId;
    u64 tv_package_id = TvId;
    Service::AM::FrontendAppletParameters params{};
    params.launch_type = Service::AM::LaunchType::ApplicationInitiated;
    SECTION("Open File without an icon") {}
    SECTION("Library entry") {
        params.program_id = TvId;
    }
    SECTION("Enter TV") {
        params.program_id = LauncherId;
        params.program_index = 1;
        launch_tv = true;
    }
    SECTION("Return to the launcher") {
        params.program_id = TvId;
        params.previous_program_index = 1;
    }
    SECTION("Retail 2.3.0 has no launcher") {
        build = Common::HexStringToArray<16>("d70ce1726c979e45ed4200e9c2b23b2a");
        launch_tv = true;
    }
    SECTION("No launcher data") {
        launcher_romfs = false;
        launch_tv = true;
    }
    SECTION("No matching program 0 package") {
        launcher_package_id += 0x2000;
        launch_tv = true;
    }
    SECTION("Unusable launcher NPDM") {
        corrupt_launcher_npdm = true;
        launch_tv = true;
    }
    SECTION("Mismatched TV package") {
        tv_package_id += 0x2000;
        launch_tv = true;
    }
    SECTION("TV update does not replace launcher data") {
        tv_update = true;
    }
    SECTION("Enter updated TV") {
        tv_update = true;
        params.program_id = LauncherId;
        params.program_index = 1;
        launch_tv = true;
    }
    TempDir t;
    const auto root = t.path / "dump";
    std::string main(0x100, '\0');
    main.replace(0, 4, "NSO0");
    std::copy(build.begin(), build.end(), main.begin() + 0x40);
    Put(root / "base/exefs/main", main);
    Put(root / "base/exefs/main.npdm",
        corrupt_launcher_npdm ? "not an npdm" : BootNpdm(LauncherId, false));
    if (launcher_romfs) {
        Put(root / "base/romfs/data", "launcher");
    }
    main[0x40] = 'T';
    Put(root / "updates/65536/exefs/main", main);
    Put(root / "updates/65536/exefs/main.npdm", BootNpdm(TvId, true));
    Put(root / "updates/65536/romfs/data", "tv");
    if (tv_update) {
        main[0x40] = 'U';
        Put(root / "updates/131072/exefs/main", main);
        Put(root / "updates/131072/exefs/main.npdm", BootNpdm(TvId, true));
        Put(root / "updates/131072/romfs/data", "updated");
    }
    const auto archive = t.path / "edition.nup";
    REQUIRE(FileSys::Nup::PackDump(root, archive) == FileSys::Nup::PackResult::Success);
    const auto file = PatchArchive(ReadAll(archive), [&](std::string& bytes, u64 toc) {
        const auto first = toc + 0x30;
        const auto second = first + 0x40;
        SetLe(bytes, first, launcher_package_id, 8);
        SetLe(bytes, second, tv_package_id, 8);
        if (tv_update) {
            SetLe(bytes, second + 0x40, TvId, 8);
        }
    });
    Put(archive, Read(file));
    ScopedSystemTestContext context;
    Core::System system;
    system.SetFilesystem(std::make_shared<FileSys::RealVfsFilesystem>());
    system.SetContentProvider(std::make_unique<FileSys::ContentProviderUnion>());
    const auto entry = Loader::GetLoader(system, file);
    REQUIRE(entry);
    u64 id{};
    REQUIRE(entry->ReadProgramId(id) == Loader::ResultStatus::Success);
    CHECK(id == TvId);
    CHECK(entry->ReadSwitch2ProgramId(id) == TvId);
    CHECK(Loader::FindSwitch2Program(file, id, 0) == TvId);
    Loader::AppLoader_NUP boot{file, params.program_index};
    REQUIRE(boot.ReadProgramId(id) == Loader::ResultStatus::Success);
    CHECK(id == (launch_tv ? TvId : LauncherId));
    CHECK(boot.ReadSwitch2ProgramId(id) ==
          (launch_tv ? std::optional<u64>{TvId} : std::nullopt));
    const auto save = FileSys::SaveDataFactory::GetFullPath(
        id, std::make_shared<FileSys::VectorVfsDirectory>(), FileSys::SaveDataSpaceId::User,
        FileSys::SaveDataType::Account, 0, {}, 0);
    CHECK(save.ends_with(launch_tv ? "/0400965017338001" : "/0100965017338000"));
    std::array<u8, 0x20> loaded_build{};
    REQUIRE(boot.ReadMainBuildId(system, loaded_build) == Loader::ResultStatus::Success);
    CHECK(loaded_build.front() == (launch_tv ? (tv_update ? 'U' : 'T') : build.front()));
    FileSys::VirtualFile romfs;
    REQUIRE(boot.ReadRomFS(romfs) == Loader::ResultStatus::Success);
    const auto tree = FileSys::ExtractRomFS(romfs);
    REQUIRE(tree);
    REQUIRE(tree->GetFile("data"));
    const auto expected = launch_tv ? (tv_update ? "updated" : "tv") : "launcher";
    CHECK(Read(tree->GetFile("data")) == expected);

    struct TestWindow final : Core::Frontend::EmuWindow {
        std::unique_ptr<Core::Frontend::GraphicsContext> CreateSharedContext() const override {
            FAIL("Allocation failure must not initialize the renderer");
            return {};
        }
        bool IsShown() const override {
            return false;
        }
    } window;
    const bool previous_switch2 = Settings::CurrentProgramIsSwitch2();
    const auto previous_frequency = Common::g_wall_clock.GetGuestCNTFRQ();
    const bool previous_global = Settings::values.memory_layout_mode.UsingGlobal();
    SCOPE_EXIT {
        Settings::SetCurrentProgramIsSwitch2(previous_switch2);
        Common::g_wall_clock.SetGuestCNTFRQ(previous_frequency);
        Settings::values.memory_layout_mode.SetGlobal(previous_global);
        Kernel::KSystemControl::SetApplicationProgramId(0);
    };
    Settings::values.memory_layout_mode.SetGlobal(false);
    Common::HostMemoryTestAccess allocations;
    REQUIRE(system.Load(window, Common::FS::PathToUTF8String(archive), params) ==
            Core::SystemResultStatus::ErrorMemoryAllocation);
    CHECK(Settings::CurrentProgramIsSwitch2() == launch_tv);
    CHECK(Common::g_wall_clock.GetGuestCNTFRQ() ==
          (launch_tv ? Common::WallClock::Switch2CNTFRQ : Common::WallClock::CNTFRQ));
}

TEST_CASE("NUP base without its own control data does not present an update's version",
          "[nup][nup-control-identity]") {
    TempDir tmp;
    const auto root = tmp.path / "Game";
    const auto update = root / "updates/65536";
    const std::string update_icon = "update icon bytes";
    Put(root / "base/exefs/main", "base main");
    Put(root / "base/exefs/main.npdm", Npdm(TitleId));
    Put(root / "base/romfs/base.bin", "base");
    Put(update / "exefs/main", "update main");
    Put(update / "exefs/main.npdm", Npdm(TitleId));
    Put(update / "romfs/update.bin", "update");
    Put(update / "icon_AmericanEnglish.dat", update_icon);

    FileSys::NACP update_source;
    update_source.raw.save_data_owner_id = TitleId;
    std::memcpy(update_source.raw.language_entries.language_entries[0].application_name.data(),
                "Update Name", 11);
    std::memcpy(update_source.raw.language_entries.language_entries[0].developer_name.data(),
                "Update Publisher", 16);
    update_source.raw.version_string = {'1', '.', '1', '.', '0'};
    const auto update_nacp = update_source.GetRawBytes();
    Put(update / "exefs/control.nacp",
        {reinterpret_cast<const char*>(update_nacp.data()), update_nacp.size()});
    update_source.raw.version_string.fill('\0');
    const auto cleared_update_nacp = update_source.GetRawBytes();

    FileSys::NACP base_source;
    base_source.raw.save_data_owner_id = TitleId;
    std::memcpy(base_source.raw.language_entries.language_entries[0].application_name.data(),
                "Base Name", 9);
    std::memcpy(base_source.raw.language_entries.language_entries[0].developer_name.data(),
                "Base Publisher", 14);
    base_source.raw.version_string = {'1', '.', '0', '.', '0'};
    const auto base_nacp = base_source.GetRawBytes();

    const auto previous_disabled = Settings::values.disabled_addons;
    SCOPE_EXIT { Settings::values.disabled_addons = previous_disabled; };
    Settings::values.disabled_addons.erase(TitleId);

    std::string expected_version;
    std::string expected_nacp_version;
    std::string expected_title;
    std::string expected_publisher;
    std::vector<u8> expected_nacp;
    bool expect_icon = true;
    bool expect_update_boot = false;

    SECTION("update enabled") {
        expected_version = "1.1.0";
        expected_nacp_version = "1.1.0";
        expected_title = "Update Name";
        expected_publisher = "Update Publisher";
        expected_nacp = update_nacp;
        expect_update_boot = true;
    }
    SECTION("all updates off, base has no control data or version tag") {
        Settings::values.disabled_addons[TitleId] = {"Update"};
        expected_title = "Update Name";
        expected_publisher = "Update Publisher";
        expected_nacp = cleared_update_nacp;
    }
    SECTION("all updates off, base has its own version tag") {
        Put(root / "base/romfs/System/Resource/ResourceSizeTable.Product.100.rsizetable", "rst");
        Settings::values.disabled_addons[TitleId] = {"Update"};
        expected_version = "1.0.0";
        expected_title = "Update Name";
        expected_publisher = "Update Publisher";
        expected_nacp = cleared_update_nacp;
    }
    SECTION("all updates off, base has its own control data") {
        Put(root / "base/control.nacp",
            {reinterpret_cast<const char*>(base_nacp.data()), base_nacp.size()});
        Settings::values.disabled_addons[TitleId] = {"Update"};
        expected_version = "1.0.0";
        expected_nacp_version = "1.0.0";
        expected_title = "Base Name";
        expected_publisher = "Base Publisher";
        expected_nacp = base_nacp;
    }
    SECTION("no update bundled, base has no control data") {
        fs::remove_all(root / "updates");
        expected_title = "Game";
        expected_publisher = "";
        expect_icon = false;
    }
    SECTION("no update bundled, base has its own control data") {
        fs::remove_all(root / "updates");
        Put(root / "base/control.nacp",
            {reinterpret_cast<const char*>(base_nacp.data()), base_nacp.size()});
        expected_version = "1.0.0";
        expected_nacp_version = "1.0.0";
        expected_title = "Base Name";
        expected_publisher = "Base Publisher";
        expected_nacp = base_nacp;
        expect_icon = false;
    }

    const auto archive = tmp.path / "Game.nup";
    REQUIRE(FileSys::Nup::PackDump(root, archive) == FileSys::Nup::PackResult::Success);
    FileSys::RealVfsFilesystem real;
    Loader::AppLoader_NUP loader{real.OpenFile(archive.string(), FileSys::OpenMode::Read)};
    std::string version;
    (void)loader.ReadDisplayVersion(version);
    CHECK(version == expected_version);
    FileSys::NACP control;
    REQUIRE(loader.ReadControlData(control) == Loader::ResultStatus::Success);
    CHECK(control.GetVersionString() == expected_nacp_version);
    CHECK(control.GetApplicationName() == expected_title);
    CHECK(control.GetDeveloperName() == expected_publisher);
    if (!expected_nacp.empty()) {
        const bool raw_matches = control.GetRawBytes() == expected_nacp;
        CHECK(raw_matches);
    }
    std::vector<u8> icon;
    if (expect_icon) {
        REQUIRE(loader.ReadIcon(icon) == Loader::ResultStatus::Success);
        CHECK(std::string(icon.begin(), icon.end()) == update_icon);
    } else {
        CHECK(loader.ReadIcon(icon) == Loader::ResultStatus::ErrorNoIcon);
    }
    CHECK(FileSys::Nup::ProbeNupMetadata(archive).display_version == expected_version);
    if (expect_update_boot) {
        CHECK(loader.ReadContainerUpdateVersion() == expected_version);
    } else {
        CHECK_FALSE(loader.ReadContainerUpdateVersion());
    }
}

TEST_CASE("Jamboree Edition with TV embedded in a Switch 1 update starts its pipe launcher",
          "[nup][boot-inputs][jamboree]") {
    constexpr u64 LauncherId = 0x0100965017338000ULL;
    constexpr u64 TvId = 0x0400965017338001ULL;
    constexpr auto Build = Common::HexStringToArray<16>("a48358d03301b958fbf997bf3cb2dc86");
    Service::AM::FrontendAppletParameters params{};
    params.launch_type = Service::AM::LaunchType::ApplicationInitiated;
    SECTION("Open File") {}
    SECTION("Library entry") {
        params.program_id = TvId;
    }
    TempDir t;
    const auto root = t.path / "dump";
    std::string main(0x100, '\0');
    main.replace(0, 4, "NSO0");
    std::copy(Build.begin(), Build.end(), main.begin() + 0x40);
    Put(root / "base/exefs/main", main);
    Put(root / "base/exefs/main.npdm", BootNpdm(LauncherId, false));
    Put(root / "base/romfs/launcher.bin", "launcher");
    Put(root / "updates/65536/exefs/main", "update main");
    Put(root / "updates/65536/exefs/main.npdm", BootNpdm(LauncherId, false));
    Put(root / "updates/65536/romfs/update.bin", "update");
    main[0x40] = 'T';
    Put(root / "updates/65536/program/1/exefs/main", main);
    Put(root / "updates/65536/program/1/exefs/main.npdm", BootNpdm(TvId, true));
    Put(root / "updates/65536/program/1/romfs/tv.bin", "tv");
    const auto archive = t.path / "edition.nup";
    REQUIRE(FileSys::Nup::PackDump(root, archive) == FileSys::Nup::PackResult::Success);
    FileSys::RealVfsFilesystem vfs;
    const auto file = vfs.OpenFile(archive.string(), FileSys::OpenMode::Read);
    REQUIRE(file);
    {
        FileSys::NupContainer container{file};
        REQUIRE(container.GetStatus() == Loader::ResultStatus::Success);
        REQUIRE(container.GetPackages().size() == 2);
        CHECK(container.GetPackages()[0].title_id == LauncherId);
        CHECK(container.GetPackages()[1].title_id == LauncherId);
    }
    ScopedSystemTestContext context;
    Core::System system;
    system.SetFilesystem(std::make_shared<FileSys::RealVfsFilesystem>());
    system.SetContentProvider(std::make_unique<FileSys::ContentProviderUnion>());
    Loader::AppLoader_NUP boot{file, params.program_index};
    u64 id{};
    REQUIRE(boot.ReadProgramId(id) == Loader::ResultStatus::Success);
    CHECK(id == LauncherId);
    CHECK(boot.ReadSwitch2ProgramId(id) == std::nullopt);
    std::array<u8, 0x20> loaded_build{};
    REQUIRE(boot.ReadMainBuildId(system, loaded_build) == Loader::ResultStatus::Success);
    CHECK(loaded_build.front() == Build.front());
    FileSys::VirtualFile romfs;
    REQUIRE(boot.ReadRomFS(romfs) == Loader::ResultStatus::Success);
    const auto tree = FileSys::ExtractRomFS(romfs);
    REQUIRE(tree);
    REQUIRE(tree->GetFile("launcher.bin"));
    CHECK(Read(tree->GetFile("launcher.bin")) == "launcher");
    REQUIRE(tree->GetFile("update.bin"));
    CHECK(Read(tree->GetFile("update.bin")) == "update");
    CHECK_FALSE(tree->GetFile("tv.bin"));
    struct TestWindow final : Core::Frontend::EmuWindow {
        std::unique_ptr<Core::Frontend::GraphicsContext> CreateSharedContext() const override {
            FAIL("Allocation failure must not initialize the renderer");
            return {};
        }
        bool IsShown() const override {
            return false;
        }
    } window;
    const bool previous_switch2 = Settings::CurrentProgramIsSwitch2();
    const auto previous_frequency = Common::g_wall_clock.GetGuestCNTFRQ();
    const bool previous_global = Settings::values.memory_layout_mode.UsingGlobal();
    SCOPE_EXIT {
        Settings::SetCurrentProgramIsSwitch2(previous_switch2);
        Common::g_wall_clock.SetGuestCNTFRQ(previous_frequency);
        Settings::values.memory_layout_mode.SetGlobal(previous_global);
        Kernel::KSystemControl::SetApplicationProgramId(0);
    };
    Settings::values.memory_layout_mode.SetGlobal(false);
    Common::HostMemoryTestAccess allocations;
    REQUIRE(system.Load(window, Common::FS::PathToUTF8String(archive), params) ==
            Core::SystemResultStatus::ErrorMemoryAllocation);
    CHECK_FALSE(Settings::CurrentProgramIsSwitch2());
    CHECK(Common::g_wall_clock.GetGuestCNTFRQ() == Common::WallClock::CNTFRQ);
}
