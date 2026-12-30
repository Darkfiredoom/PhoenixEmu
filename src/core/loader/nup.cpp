// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/loader/nup.h"

#include <algorithm>
#include <cstring>
#include <string_view>

#include "common/common_funcs.h"
#include "common/game_presets.h"
#include "common/hex_util.h"
#include "common/logging.h"
#include "common/settings.h"
#include "common/string_util.h"
#include "core/core.h"
#include "core/file_sys/common_funcs.h"
#include "core/file_sys/nup_container.h"
#include "core/file_sys/control_metadata.h"
#include "core/file_sys/patch_manager.h"
#include "core/file_sys/program_metadata.h"
#include "core/file_sys/romfs.h"
#include "core/file_sys/romfs_factory.h"
#include "core/file_sys/vfs/vfs_vector.h"
#include "core/hle/kernel/k_process.h"
#include "core/hle/service/filesystem/filesystem.h"
#include "core/loader/deconstructed_rom_directory.h"
#include "core/loader/nso.h"

namespace Loader {

namespace {

using FileSys::NupContainer;

// NACP stores 16 uncompressed language entries; map BCP-47 tags onto them.
struct LanguageSlot {
    std::string_view tag;
    std::size_t index;
};

constexpr std::array<LanguageSlot, 18> LanguageSlots{{
    {"en-us", 0},   {"en-gb", 1},  {"ja", 2},     {"fr", 3},     {"de", 4},
    {"es-419", 5},  {"es", 6},     {"it", 7},     {"nl", 8},     {"fr-ca", 9},
    {"pt", 10},     {"ru", 11},    {"ko", 12},    {"zh-hant", 13}, {"zh-hans", 14},
    {"pt-br", 15},  {"pl", 16},    {"th", 17},
}};

void CopyNameToEntry(FileSys::LanguageEntry& entry, std::string_view name) {
    const std::size_t length = std::min(name.size(), entry.application_name.size() - 1);
    std::memcpy(entry.application_name.data(), name.data(), length);
    entry.application_name[length] = '\0';
}

void CopyDeveloperToEntry(FileSys::LanguageEntry& entry, std::string_view developer) {
    const std::size_t length = std::min(developer.size(), entry.developer_name.size() - 1);
    std::memcpy(entry.developer_name.data(), developer.data(), length);
    entry.developer_name[length] = '\0';
}

std::unique_ptr<FileSys::NACP> BuildNacp(const NupContainer::PackageInfo& base,
                                         const std::string& version,
                                         const std::vector<u8>& raw_control) {
    if (!raw_control.empty()) {
        return std::make_unique<FileSys::NACP>(
            std::make_shared<FileSys::VectorVfsFile>(raw_control, "control.nacp"));
    }
    const std::string& effective_title =
        !base.title_name.empty() ? base.title_name : base.source_dump;
    if (effective_title.empty() && base.localized_titles.empty() && base.publisher.empty() &&
        version.empty()) {
        return nullptr;
    }
    auto nacp = std::make_unique<FileSys::NACP>();
    nacp->raw.supported_languages = static_cast<FileSys::SupportedLanguage>(0x3FFFF);

    for (const auto& [lang, name] : base.localized_titles) {
        for (const auto& slot : LanguageSlots) {
            // The uncompressed RawNACP only stores 16 entries; Polish/Thai exist
            // only in the compressed format, so they fall back to the default.
            if (slot.index < 16 && slot.tag == lang) {
                CopyNameToEntry(nacp->raw.language_entries.language_entries[slot.index], name);
            }
        }
    }
    // Slot 0 is en-us; an exact en-us localized title wins over the default title (SPEC 5.1).
    auto& english = nacp->raw.language_entries.language_entries[0];
    if (!effective_title.empty() && english.application_name[0] == '\0') {
        CopyNameToEntry(english, effective_title);
    }
    if (!base.publisher.empty()) {
        for (auto& entry : nacp->raw.language_entries.language_entries) {
            CopyDeveloperToEntry(entry, base.publisher);
        }
    }
    if (!version.empty()) {
        const std::size_t length = std::min(version.size(), nacp->raw.version_string.size() - 1);
        std::memcpy(nacp->raw.version_string.data(), version.data(), length);
        nacp->raw.version_string[length] = '\0';
    }
    nacp->raw.save_data_owner_id = base.title_id;

    nacp->language_entries.resize(16);
    std::memcpy(nacp->language_entries.data(), nacp->raw.language_entries.language_entries.data(),
                sizeof(nacp->raw.language_entries.language_entries));
    return nacp;
}

bool IsAddonDisabled(u64 title_id, std::string_view name) {
    const auto it = Settings::values.disabled_addons.find(title_id);
    return it != Settings::values.disabled_addons.end() &&
           std::find(it->second.begin(), it->second.end(), name) != it->second.end();
}

std::optional<u64> ReadSwitch2ProgramIdFromExefs(const FileSys::VirtualDir& exefs) {
    const auto npdm = exefs != nullptr ? exefs->GetFile("main.npdm") : nullptr;
    if (npdm == nullptr) {
        return std::nullopt;
    }
    FileSys::ProgramMetadata metadata;
    if (metadata.Load(npdm) != ResultStatus::Success || !metadata.IsSwitch2()) {
        return std::nullopt;
    }
    return metadata.GetTitleID();
}

std::optional<NupContainer::ProgramSelection> FindJamboreeLauncher(
    NupContainer& nup, const NupContainer::ProgramSelection& selected,
    std::string_view& reject_reason) {
    constexpr u64 LauncherId = 0x0100965017338000ULL;
    constexpr auto LauncherBuild = Common::HexStringToArray<16>("a48358d03301b958fbf997bf3cb2dc86");
    const auto reject = [&reject_reason](std::string_view reason) {
        reject_reason = reason;
        return std::nullopt;
    };
    const auto base = nup.FindPackage(NupContainer::PackageKind::Base, LauncherId);
    if (!base) {
        return reject("no matching launcher package");
    }
    if (selected.program_id != Settings::MarioPartyJamboreeNx2ProgramId) {
        return reject("selected program is not Jamboree TV");
    }
    if (selected.embedded_program_path.empty() &&
        nup.GetPackages()[selected.package_index].title_id !=
            Settings::MarioPartyJamboreeNx2ProgramId) {
        return reject("selected package is not Jamboree TV");
    }
    const auto exefs = nup.GetExeFSDir(*base);
    const auto npdm = exefs ? exefs->GetFile("main.npdm") : nullptr;
    FileSys::ProgramMetadata metadata;
    if (!npdm || metadata.Load(npdm) != ResultStatus::Success || metadata.IsSwitch2() ||
        metadata.GetTitleID() != LauncherId) {
        return reject("launcher NPDM is not the verified Switch 1 launcher");
    }
    const auto main = exefs->GetFile("main");
    NSOHeader header{};
    if (!main || main->ReadObject(&header) != sizeof(header) ||
        header.magic != Common::MakeMagic('N', 'S', 'O', '0')) {
        return reject("launcher main is not an NSO");
    }
    if (!std::equal(LauncherBuild.begin(), LauncherBuild.end(), header.build_id.begin())) {
        return reject("launcher main build is not verified");
    }
    if (!nup.GetRomFSDir(*base)) {
        return reject("launcher RomFS is missing");
    }
    return NupContainer::ProgramSelection{*base, exefs, LauncherId};
}

// An update only borrows a base with the same application title ID. Peek package records first;
// do not decompress a directory full of unrelated containers while opening or refreshing a game.
std::unique_ptr<NupContainer> FindCompanionBase(const FileSys::VirtualFile& update_file,
                                                u64 update_title_id,
                                                std::optional<std::size_t>& out_index) {
    out_index.reset();
    if (update_file == nullptr) {
        return nullptr;
    }
    const auto directory = update_file->GetContainingDirectory();
    if (directory == nullptr) {
        return nullptr;
    }
    auto candidates = directory->GetFiles();
    std::sort(candidates.begin(), candidates.end(), [](const auto& a, const auto& b) {
        return a->GetName() < b->GetName();
    });
    const auto update_base_id = FileSys::GetBaseTitleID(update_title_id);
    for (const auto& candidate : candidates) {
        if (candidate == nullptr || candidate->GetName() == update_file->GetName() ||
            Common::ToLower(candidate->GetExtension()) != "nup") {
            continue;
        }
        const auto peeked = NupContainer::PeekBaseTitleId(candidate);
        if (!peeked || FileSys::GetBaseTitleID(*peeked) != update_base_id) {
            continue;
        }
        auto container = std::make_unique<NupContainer>(candidate);
        if (container->GetStatus() != ResultStatus::Success) {
            continue;
        }
        const auto index = container->FindBasePackage();
        if (!index || FileSys::GetBaseTitleID(container->GetPackages()[*index].title_id) !=
                          update_base_id || container->GetExeFSDir(*index) == nullptr) {
            continue;
        }
        out_index = index;
        return container;
    }
    return nullptr;
}

} // namespace

AppLoader_NUP::AppLoader_NUP(FileSys::VirtualFile file_)
    : AppLoader_NUP(std::move(file_), std::nullopt) {}

AppLoader_NUP::AppLoader_NUP(FileSys::VirtualFile file_, std::optional<std::size_t> launch_index)
    : AppLoader(std::move(file_)), nup(std::make_unique<NupContainer>(file)) {
    if (nup->GetStatus() != ResultStatus::Success) {
        return;
    }

    const auto base_index = nup->FindBasePackage();
    const auto update_index = nup->FindEnabledUpdatePackage();
    selected_update_index = update_index;
    if (!base_index && update_index) {
        const auto& update = nup->GetPackages()[*update_index];
        base_nup = FindCompanionBase(file, update.title_id, base_nup_index);
        if (base_nup && base_nup_index) {
            LOG_INFO(Loader, "NUP update uses companion base {:016X}",
                     base_nup->GetPackages()[*base_nup_index].title_id);
        }
    }
    auto selected = nup->SelectProgram(update_index);
    if (!selected) {
        LOG_ERROR(Loader, "NUP container has no package with a usable ExeFS");
        return;
    }

    const auto& packages = nup->GetPackages();
    switch2_program_id = ReadSwitch2ProgramIdFromExefs(selected->exefs);
    if (launch_index == std::size_t{0} &&
        switch2_program_id == Settings::MarioPartyJamboreeNx2ProgramId) {
        const bool selected_from_update = update_index && selected->package_index == *update_index;
        const bool update_matches = !update_index || selected_from_update ||
                                    packages[*update_index].title_id == *switch2_program_id;
        if (update_matches) {
            std::string_view reject_reason;
            if (auto launcher = FindJamboreeLauncher(*nup, *selected, reject_reason)) {
                LOG_INFO(Loader, "Jamboree TV selected; booting the verified pipe launcher");
                selected = std::move(launcher);
                switch2_program_id.reset();
                jamboree_launcher = true;
                jamboree_launcher_index = selected->package_index;
            } else {
                LOG_INFO(Loader,
                         "Jamboree TV selected; keeping it instead of the pipe launcher: {}",
                         reject_reason);
            }
        } else {
            LOG_INFO(Loader,
                     "Jamboree TV selected; keeping it instead of the pipe launcher: enabled "
                     "update belongs to another program");
        }
    }
    const bool boot_is_base = packages[selected->package_index].kind == NupContainer::PackageKind::Base;
    if (boot_is_base) {
        boot_base_package = selected->package_index;
    } else if (const auto matching_base =
                   nup->FindPackage(NupContainer::PackageKind::Base, selected->program_id)) {
        boot_base_package = *matching_base;
    } else {
        boot_base_package = base_index;
    }

    const auto program_index = boot_is_base
                                   ? selected->package_index
                                   : (base_index && nup->GetExeFSDir(*base_index) != nullptr
                                          ? *base_index
                                          : selected->package_index);
    const auto& program = packages[program_index];
    base_title_id = selected->program_id;
    boot_program_package = selected->package_index;
    embedded_program_path = selected->embedded_program_path;

    const auto* raw_control = &program.nacp;
    NupContainer::PackageInfo meta;
    meta.title_id = program.title_id;
    meta.title_name = program.title_name;
    meta.localized_titles = program.localized_titles;
    meta.source_dump = program.source_dump;
    meta.publisher = program.publisher;
    meta.icon = program.icon;
    meta.localized_icons = program.localized_icons;
    if (base_nup && base_nup_index) {
        const auto& companion = base_nup->GetPackages()[*base_nup_index];
        if (raw_control->empty() && !companion.nacp.empty()) {
            raw_control = &companion.nacp;
        }
        if (!companion.title_name.empty()) {
            meta.title_name = companion.title_name;
        }
        if (!companion.localized_titles.empty()) {
            meta.localized_titles = companion.localized_titles;
        }
        if (!companion.source_dump.empty()) {
            meta.source_dump = companion.source_dump;
        }
        if (!companion.publisher.empty()) {
            meta.publisher = companion.publisher;
        }
        if (!companion.icon.empty() || !companion.localized_icons.empty()) {
            meta.icon = companion.icon;
            meta.localized_icons = companion.localized_icons;
        }
    }
    if (base_index && *base_index != program_index) {
        const auto& base = nup->GetPackages()[*base_index];
        if (raw_control->empty()) {
            raw_control = &base.nacp;
        }
        if (!base.title_name.empty()) {
            meta.title_name = base.title_name;
        }
        if (!base.localized_titles.empty()) {
            meta.localized_titles = base.localized_titles;
        }
        if (!base.source_dump.empty()) {
            meta.source_dump = base.source_dump;
        }
        if (!base.publisher.empty()) {
            meta.publisher = base.publisher;
        }
        if (!base.icon.empty() || !base.localized_icons.empty()) {
            meta.icon = base.icon;
            meta.localized_icons = base.localized_icons;
        }
    }
    display_title = meta.title_name;
    for (const auto& [lang, name] : meta.localized_titles) {
        if (lang == "en-us" && !name.empty()) {
            display_title = name;
        }
    }
    const auto exefs = selected->exefs;
    if (exefs == nullptr || exefs->GetFile("main") == nullptr ||
        exefs->GetFile("main.npdm") == nullptr) {
        LOG_ERROR(Loader, "NUP package has no usable ExeFS");
        return;
    }
    secondary_loader = std::make_unique<AppLoader_DeconstructedRomDirectory>(exefs, true);
    has_program = true;

    if (update_index) {
        const auto& update = nup->GetPackages()[*update_index];
        if (update.title_id == program.title_id && !update.nacp.empty()) {
            raw_control = &update.nacp;
        }
        display_version = update.DisplayVersion();
    } else {
        display_version = program.DisplayVersion();
    }
    nacp_file = BuildNacp(meta, display_version, *raw_control);
    if (nacp_file) {
        std::vector<u64> carried;
        ReadAddOnTitleIds(carried);
        if (!carried.empty()) {
            nacp_file->raw.dlc_base_title_id =
                FileSys::ResolveAOCBaseTitleID(base_title_id, 0, carried);
        }
    }
    if (!meta.icon.empty()) {
        icon_file = std::make_shared<FileSys::VectorVfsFile>(meta.icon, "icon.dat");
    } else {
        for (const auto& [lang, icon] : meta.localized_icons) {
            if (lang == "en-us") {
                icon_file = std::make_shared<FileSys::VectorVfsFile>(icon, "icon_" + lang + ".dat");
            }
        }
        if (icon_file == nullptr && !meta.localized_icons.empty()) {
            icon_file = std::make_shared<FileSys::VectorVfsFile>(
                meta.localized_icons.front().second, "icon.dat");
        }
    }

    const auto addon_count = std::count_if(nup->GetPackages().begin(), nup->GetPackages().end(),
                                           [](const auto& package) {
                                               return package.kind ==
                                                      NupContainer::PackageKind::Addon;
                                           });
    if (addon_count > 0) {
        LOG_INFO(Loader, "NUP container carries {} add-on content package(s)", addon_count);
    }
}

AppLoader_NUP::~AppLoader_NUP() = default;

FileType AppLoader_NUP::IdentifyType(const FileSys::VirtualFile& nup_file) {
    return FileSys::NupContainer::IsNupFile(nup_file) ? FileType::NUP : FileType::Error;
}

AppLoader::LoadResult AppLoader_NUP::Load(Kernel::KProcess& process, Core::System& system) {
    if (is_loaded) {
        return {ResultStatus::ErrorAlreadyLoaded, {}};
    }
    if (nup->GetStatus() != ResultStatus::Success) {
        return {nup->GetStatus(), {}};
    }
    if (!has_program || secondary_loader == nullptr) {
        return {ResultStatus::ErrorNUPNoBasePackage, {}};
    }

    const auto result = secondary_loader->Load(process, system);
    if (result.first != ResultStatus::Success) {
        return result;
    }

    system.GetFileSystemController().RegisterProcess(
        process.GetProcessId(), base_title_id,
        std::make_shared<FileSys::RomFSFactory>(*this, system.GetContentProvider(),
                                                system.GetFileSystemController()));

    is_loaded = true;
    return result;
}

ResultStatus AppLoader_NUP::VerifyIntegrity(
    std::function<bool(size_t, size_t)> progress_callback) {
    if (nup->GetStatus() != ResultStatus::Success) {
        return nup->GetStatus();
    }
    return nup->VerifyIntegrity(std::move(progress_callback));
}

std::vector<FileSys::Patch> AppLoader_NUP::GetCarriedPatches() const {
    std::vector<FileSys::Patch> out;
    if (!has_program) {
        return out;
    }
    // An update-only file is the bootable program, not an optional layer over a local base.
    const auto base_index = nup->FindBasePackage();
    const auto update_index = nup->FindBestUpdatePackage();
    if (base_index && update_index) {
        const auto& update = nup->GetPackages()[*update_index];
        out.push_back({
            .enabled = selected_update_index.has_value(),
            .name = "Update",
            .version = update.DisplayVersion(),
            .type = FileSys::PatchType::Update,
            .program_id = base_title_id,
            .title_id = update.title_id,
            .source = FileSys::PatchSource::Packed,
            .numeric_version = update.version,
        });
    }
    std::vector<u64> addons;
    for (const auto& package : nup->GetPackages()) {
        const u64 pkg_base = FileSys::GetBaseTitleID(package.title_id);
        const u64 alt_base = AlternateAddonApplicationId();
        if (package.kind == NupContainer::PackageKind::Addon &&
            (pkg_base == FileSys::GetBaseTitleID(base_title_id) ||
             (alt_base != 0 && pkg_base == alt_base)) &&
            std::find(addons.begin(), addons.end(), package.title_id) == addons.end()) {
            addons.push_back(package.title_id);
        }
    }
    if (!addons.empty()) {
        std::sort(addons.begin(), addons.end());
        std::string ids;
        for (const u64 title_id : addons) {
            ids += fmt::format("{}{}", ids.empty() ? "" : ", ", FileSys::GetAOCID(title_id));
        }
        out.push_back({
            .enabled = !IsAddonDisabled(base_title_id, "DLC"),
            .name = "DLC",
            .version = std::move(ids),
            .type = FileSys::PatchType::DLC,
            .program_id = base_title_id,
            .title_id = base_title_id,
            .source = FileSys::PatchSource::Packed,
        });
    }
    return out;
}

ResultStatus AppLoader_NUP::ReadCarriedPatches(std::vector<FileSys::Patch>& out_patches) const {
    if (!has_program) {
        return ResultStatus::ErrorNotInitialized;
    }
    auto carried = GetCarriedPatches();
    out_patches.insert(out_patches.end(), std::make_move_iterator(carried.begin()),
                       std::make_move_iterator(carried.end()));
    return ResultStatus::Success;
}

u64 AppLoader_NUP::AlternateAddonApplicationId() const {
    const u64 native_base = FileSys::GetBaseTitleID(base_title_id);
    const u64 legacy_base = FileSys::GetSwitch1ApplicationID(native_base);
    if (native_base == legacy_base || (base_title_id & 0xF) == 0) {
        return 0;
    }
    return legacy_base;
}

ResultStatus AppLoader_NUP::ReadAddOnTitleIds(std::vector<u64>& out_title_ids) {
    if (nup->GetStatus() != ResultStatus::Success) {
        return nup->GetStatus();
    }
    const u64 native_base = FileSys::GetBaseTitleID(base_title_id);
    const u64 alt_base = AlternateAddonApplicationId();
    for (const auto& package : nup->GetPackages()) {
        if (package.kind != NupContainer::PackageKind::Addon) {
            continue;
        }
        const u64 pkg_base = FileSys::GetBaseTitleID(package.title_id);
        if (pkg_base != native_base && (alt_base == 0 || pkg_base != alt_base)) {
            continue;
        }
        if (std::find(out_title_ids.begin(), out_title_ids.end(), package.title_id) ==
            out_title_ids.end()) {
            out_title_ids.push_back(package.title_id);
        }
        // Alias missing counterpart ID for Switch 2 Editions so either lookup resolves it.
        if (alt_base != 0 && package.title_id == FileSys::GetAOCBaseTitleID(pkg_base) +
                                                     FileSys::GetAOCID(package.title_id)) {
            const u64 counterpart =
                FileSys::GetAOCBaseTitleID(pkg_base == native_base ? alt_base : native_base) +
                FileSys::GetAOCID(package.title_id);
            if (std::find(out_title_ids.begin(), out_title_ids.end(), counterpart) ==
                out_title_ids.end()) {
                out_title_ids.push_back(counterpart);
            }
        }
    }
    return ResultStatus::Success;
}

ResultStatus AppLoader_NUP::ReadAddOnRomFS(u64 title_id, FileSys::VirtualFile& out_file) {
    if (nup->GetStatus() != ResultStatus::Success) {
        return nup->GetStatus();
    }
    const u64 native_base = FileSys::GetBaseTitleID(base_title_id);
    const u64 alt_base = AlternateAddonApplicationId();
    const u64 req_base = FileSys::GetBaseTitleID(title_id);
    if ((req_base != native_base && (alt_base == 0 || req_base != alt_base)) ||
        IsAddonDisabled(base_title_id, "DLC")) {
        return ResultStatus::ErrorNoRomFS;
    }
    std::scoped_lock lock{addon_romfs_mutex};
    if (const auto it = addon_romfs.find(title_id); it != addon_romfs.end()) {
        out_file = it->second;
        return ResultStatus::Success;
    }
    const u64 counterpart =
        alt_base != 0 && title_id == FileSys::GetAOCBaseTitleID(req_base) + FileSys::GetAOCID(title_id)
            ? FileSys::GetAOCBaseTitleID(req_base == native_base ? alt_base : native_base) +
                  FileSys::GetAOCID(title_id)
            : 0;
    std::optional<std::size_t> index;
    const auto& packages = nup->GetPackages();
    for (const u64 target_id : {title_id, counterpart}) {
        if (target_id == 0) {
            continue;
        }
        for (std::size_t i = 0; i < packages.size(); ++i) {
            if (packages[i].kind == NupContainer::PackageKind::Addon &&
                packages[i].title_id == target_id &&
                (!index || packages[i].version > packages[*index].version)) {
                index = i;
            }
        }
        if (index) {
            break;
        }
    }
    const auto directory = index ? nup->GetRomFSDir(*index) : FileSys::VirtualDir{};
    if (directory == nullptr) {
        return ResultStatus::ErrorNoRomFS;
    }
    auto romfs = FileSys::CreateRomFS(directory);
    if (romfs == nullptr) {
        return ResultStatus::ErrorNoRomFS;
    }
    addon_romfs.emplace(title_id, romfs);
    out_file = std::move(romfs);
    return ResultStatus::Success;
}

ResultStatus AppLoader_NUP::ReadRomFS(FileSys::VirtualFile& out_file) {
    // NupContainer lazily builds its directory caches; serialize those builds with add-on opens.
    std::scoped_lock lock{addon_romfs_mutex};
    FileSys::VirtualDir base_romfs;
    if (base_nup && base_nup_index) {
        base_romfs = base_nup->GetRomFSDir(*base_nup_index);
    } else if (boot_base_package) {
        base_romfs = nup->GetRomFSDir(*boot_base_package);
    }
    auto update_index = selected_update_index;
    if (update_index && boot_base_package && *update_index != boot_program_package) {
        const auto& packages = nup->GetPackages();
        const u64 update_tid = packages[*update_index].title_id;
        if (update_tid != base_title_id &&
            (jamboree_launcher ||
             std::ranges::any_of(packages, [update_tid](const auto& package) {
                 return package.kind == NupContainer::PackageKind::Base &&
                        package.title_id == update_tid;
             }))) {
            update_index.reset();
        }
    }
    const auto update_romfs =
        update_index ? nup->GetRomFSDir(*update_index) : FileSys::VirtualDir{};
    const auto native_romfs =
        embedded_program_path.empty()
            ? FileSys::VirtualDir{}
            : nup->GetPackageSubdirectory(boot_program_package,
                                          fmt::format("{}/romfs", embedded_program_path));
    // A standalone update carries the complete merged tree; a base+update pair
    // overlays the update onto the base (SPEC §4.1.4).
    auto merged = FileSys::NupContainer::MergeShadowDirs(base_romfs, update_romfs);
    const auto dlc_disabled = [](u64 id) {
        const auto& disabled = Settings::values.disabled_addons;
        const auto it = disabled.find(id);
        return it != disabled.end() &&
               std::find(it->second.begin(), it->second.end(), "DLC") != it->second.end();
    };
    const auto upgrade_program_id = switch2_program_id.value_or(0);
    if (upgrade_program_id != 0 && !dlc_disabled(base_title_id) &&
        !dlc_disabled(upgrade_program_id) &&
        !dlc_disabled(FileSys::GetBaseTitleID(upgrade_program_id))) {
        if (const auto pack_index = nup->FindUpgradePack(upgrade_program_id)) {
            LOG_INFO(Loader, "NUP upgrade pack {:016X} layered over the update",
                     nup->GetPackages()[*pack_index].title_id);
            merged =
                FileSys::NupContainer::MergeShadowDirs(merged, nup->GetRomFSDir(*pack_index));
        }
    }
    merged = FileSys::NupContainer::MergeShadowDirs(merged, native_romfs);
    if (merged == nullptr) {
        return ResultStatus::ErrorNoRomFS;
    }
    out_file = FileSys::CreateRomFS(merged);
    if (out_file == nullptr) {
        return ResultStatus::ErrorNoRomFS;
    }
    return ResultStatus::Success;
}

bool AppLoader_NUP::IsRomFSUpdatable() const {
    // The update is already merged into the exposed RomFS.
    return false;
}

std::optional<u64> AppLoader_NUP::ReadSwitch2ProgramId(u64) const {
    return switch2_program_id;
}

ResultStatus AppLoader_NUP::ReadProgramId(u64& out_program_id) {
    if (!has_program) {
        return ResultStatus::ErrorNotInitialized;
    }
    out_program_id = base_title_id;
    return ResultStatus::Success;
}

ResultStatus AppLoader_NUP::ReadProgramIds(std::vector<u64>& out_program_ids) {
    if (!has_program) {
        return ResultStatus::ErrorNotInitialized;
    }
    for (const auto& package : nup->GetPackages()) {
        if (package.kind != NupContainer::PackageKind::Addon && package.title_id != 0 &&
            std::find(out_program_ids.begin(), out_program_ids.end(), package.title_id) ==
                out_program_ids.end()) {
            out_program_ids.push_back(package.title_id);
        }
    }
    if (out_program_ids.empty()) {
        out_program_ids.push_back(base_title_id);
    }
    return ResultStatus::Success;
}

ResultStatus AppLoader_NUP::ReadProgramRomFS(u64 program_id, FileSys::VirtualFile& out_file) {
    if (!has_program) {
        return ResultStatus::ErrorNotInitialized;
    }
    if (program_id == base_title_id) {
        return ReadRomFS(out_file);
    }
    std::scoped_lock lock{addon_romfs_mutex};
    const auto base_idx = nup->FindBasePackage(program_id);
    const auto upd_idx = nup->FindBestUpdatePackage(program_id);
    const FileSys::VirtualDir base_dir = base_idx ? nup->GetRomFSDir(*base_idx)
                                                  : FileSys::VirtualDir{};
    const FileSys::VirtualDir upd_dir = upd_idx ? nup->GetRomFSDir(*upd_idx)
                                                : FileSys::VirtualDir{};
    const auto merged = FileSys::NupContainer::MergeShadowDirs(base_dir, upd_dir);
    if (merged == nullptr) {
        return ResultStatus::ErrorNoRomFS;
    }
    out_file = FileSys::CreateRomFS(merged);
    return out_file != nullptr ? ResultStatus::Success : ResultStatus::ErrorNoRomFS;
}

ResultStatus AppLoader_NUP::ReadIcon(std::vector<u8>& buffer) {
    if (icon_file == nullptr) {
        return ResultStatus::ErrorNoIcon;
    }
    buffer = icon_file->ReadAllBytes();
    return ResultStatus::Success;
}

ResultStatus AppLoader_NUP::ReadTitle(std::string& title) {
    if (!display_title.empty()) {
        title = display_title;
        return ResultStatus::Success;
    }
    if (nacp_file == nullptr) {
        return ResultStatus::ErrorNoControl;
    }
    title = nacp_file->GetApplicationName();
    if (title.empty()) {
        return ResultStatus::ErrorNoControl;
    }
    return ResultStatus::Success;
}

std::optional<std::string> AppLoader_NUP::ReadContainerUpdateVersion() const {
    if (!has_program || !selected_update_index) {
        return std::nullopt;
    }
    return display_version;
}

ResultStatus AppLoader_NUP::ReadDisplayVersion(std::string& version) {
    if (display_version.empty()) {
        return AppLoader::ReadDisplayVersion(version);
    }
    version = display_version;
    return ResultStatus::Success;
}

ResultStatus AppLoader_NUP::ReadControlData(FileSys::NACP& control) {
    if (nacp_file == nullptr) {
        return ResultStatus::ErrorNoControl;
    }
    control = *nacp_file;
    return ResultStatus::Success;
}

ResultStatus AppLoader_NUP::ReadNSOModules(Modules& modules) {
    if (secondary_loader == nullptr) {
        return ResultStatus::ErrorNotInitialized;
    }
    return secondary_loader->ReadNSOModules(modules);
}

ResultStatus AppLoader_NUP::ReadMainBuildId(Core::System& system,
                                            std::array<u8, 0x20>& build_id) {
    if (secondary_loader == nullptr) {
        return ResultStatus::ErrorNotInitialized;
    }
    return secondary_loader->ReadMainBuildId(system, build_id);
}

} // namespace Loader
