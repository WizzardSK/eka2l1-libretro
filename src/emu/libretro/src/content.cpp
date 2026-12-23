// Copyright (c) 2026 EKA2L1 Team.
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Turning what a frontend hands over into something Symbian can run. See
// CONTENT_MODEL.md next to this file for why that is three steps rather than
// one, and which parts of it are still open questions.

#include <libretro.h>
#include <libretro_state.h>

#include <common/algorithm.h>
#include <common/log.h>
#include <common/path.h>
#include <common/pystr.h>
#include <loader/sis.h>
#include <package/manager.h>
#include <services/applist/applist.h>
#include <system/devices.h>
#include <system/installation/firmware.h>
#include <system/installation/rpkg.h>
#include <utils/apacmd.h>

#include <common/archive.h>
#include <common/fileutils.h>

#include <algorithm>
#include <cctype>
#include <regex>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <set>
#include <sstream>
#include <vector>

namespace fs = std::filesystem;

// main.cpp: the frontend's VFS, if it has one
extern const retro_vfs_interface *libretro_vfs;

namespace eka2l1::libretro {
    namespace {
        std::string lowercase_extension(const std::string &path) {
            const std::string ext = eka2l1::path_extension(path);
            std::string lowered = ext;
            std::transform(lowered.begin(), lowered.end(), lowered.begin(),
                [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            return lowered;
        }

        bool is_package(const std::string &path) {
            const std::string ext = lowercase_extension(path);
            return (ext == ".sis") || (ext == ".sisx") || (ext == ".n-gage");
        }

        // A classic N-Gage game card: the contents of its MMC - system\apps\<game>\
        // and whatever else it carries - as a folder or an archive of one
        // (the No-Intro sets are zips of exactly that).
        bool is_game_card(const std::string &path) {
            const std::string ext = lowercase_extension(path);
            std::error_code ec;
            return (ext == ".zip") || (ext == ".7z") || (ext == ".rar") || fs::is_directory(path, ec);
        }

        // The game's folders on the card: system/apps/<name>/<name>.app. A
        // card can carry two builds of one title, <code> and <code>_1; the
        // installer registers the one it will run and takes the other's .aif
        // away, so which one runs is known only once it is installed.
        std::vector<std::string> game_card_app_folders(const std::string &path) {
            static const std::regex app_entry(R"((^|/)system/apps/([^/]+)/([^/]+)\.app$)", std::regex::icase);
            std::vector<std::string> paths;
            std::error_code ec;
            if (fs::is_directory(path, ec)) {
                for (auto it = fs::recursive_directory_iterator(path, ec); !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
                    std::string rel = fs::relative(it->path(), path, ec).generic_string();
                    paths.push_back(rel);
                }
            } else {
                std::vector<common::archive_entry_info> entries;
                if (!common::list_archive(eka2l1::host_path{ path }, entries)) {
                    return {};
                }
                for (const auto &entry : entries) {
                    paths.push_back(entry.path);
                }
            }
            std::vector<std::string> folders;
            for (const std::string &p : paths) {
                std::smatch m;
                if (std::regex_search(p, m, app_entry) && common::compare_ignore_case(m[2].str().c_str(), m[3].str().c_str()) == 0) {
                    folders.push_back(m[2].str());
                }
            }
            return folders;
        }

        // Content the frontend hands over as a URI (saf://..., Android's Play
        // Store RetroArch) cannot be opened by the OS; it is read through the
        // frontend's VFS. A scheme, then "://".
        bool is_uri(const std::string &path) {
            if (path.empty() || !std::isalpha(static_cast<unsigned char>(path[0])))
                return false;
            for (std::size_t i = 1; i < path.size(); i++) {
                const char c = path[i];
                if (c == ':')
                    return path.compare(i, 3, "://") == 0;
                if (!std::isalnum(static_cast<unsigned char>(c)) && c != '+' && c != '-' && c != '.')
                    return false;
            }
            return false;
        }

        std::uintmax_t content_size(const std::string &path) {
            if (is_uri(path)) {
                if (!libretro_vfs)
                    return 0;
                retro_vfs_file_handle *handle = libretro_vfs->open(path.c_str(), RETRO_VFS_FILE_ACCESS_READ, RETRO_VFS_FILE_ACCESS_HINT_NONE);
                if (!handle)
                    return 0;
                const std::int64_t size = libretro_vfs->size(handle);
                libretro_vfs->close(handle);
                return size > 0 ? static_cast<std::uintmax_t>(size) : 0;
            }
            std::error_code ec;
            const std::uintmax_t size = fs::file_size(path, ec);
            return ec ? 0 : size;
        }

        // A URI's file copied to dest through the VFS, in chunks.
        bool copy_from_vfs(const std::string &uri, const std::string &dest) {
            if (!libretro_vfs) {
                LOG_ERROR(FRONTEND_CMDLINE, "{} can only be read through the frontend's VFS, which it does not offer", uri);
                return false;
            }
            retro_vfs_file_handle *handle = libretro_vfs->open(uri.c_str(), RETRO_VFS_FILE_ACCESS_READ, RETRO_VFS_FILE_ACCESS_HINT_NONE);
            if (!handle) {
                LOG_ERROR(FRONTEND_CMDLINE, "The frontend cannot open {}", uri);
                return false;
            }
            std::ofstream out(dest, std::ios::binary | std::ios::trunc);
            std::vector<char> buffer(1 << 20);
            bool ok = out.is_open();
            while (ok) {
                const std::int64_t got = libretro_vfs->read(handle, buffer.data(), buffer.size());
                if (got < 0) {
                    ok = false;
                    break;
                }
                if (got == 0)
                    break;
                out.write(buffer.data(), got);
                ok = static_cast<bool>(out);
            }
            libretro_vfs->close(handle);
            return ok;
        }

        bool read_from_vfs(const std::string &uri, std::string &text) {
            if (!libretro_vfs)
                return false;
            retro_vfs_file_handle *handle = libretro_vfs->open(uri.c_str(), RETRO_VFS_FILE_ACCESS_READ, RETRO_VFS_FILE_ACCESS_HINT_NONE);
            if (!handle)
                return false;
            const std::int64_t size = libretro_vfs->size(handle);
            bool ok = size >= 0;
            if (ok) {
                text.resize(static_cast<std::size_t>(size));
                ok = (size == 0) || (libretro_vfs->read(handle, text.data(), static_cast<std::uint64_t>(size)) == size);
            }
            libretro_vfs->close(handle);
            return ok;
        }
    }

    namespace {
        // One firmware dump: a .vpl beside its parts, or a ROM image with its
        // RPKG (or without one, when the image holds everything)
        struct firmware_dump {
            std::string vpl_path, rom_path, rpkg_path;
            // What it is remembered by once installed: the file name and size
            // of its .vpl or ROM
            std::string key;
        };

        bool find_dump(const fs::path &dir, firmware_dump &dump) {
            std::error_code ec;
            for (const auto &entry : fs::directory_iterator(dir, ec)) {
                if (!entry.is_regular_file(ec)) {
                    continue;
                }

                const std::string path = entry.path().string();
                const std::string ext = lowercase_extension(path);

                if ((ext == ".vpl") && dump.vpl_path.empty()) {
                    dump.vpl_path = path;
                } else if (((ext == ".rom") || (ext == ".fpsx")) && dump.rom_path.empty()) {
                    dump.rom_path = path;
                } else if ((ext == ".rpkg") && dump.rpkg_path.empty()) {
                    dump.rpkg_path = path;
                }
            }

            const std::string &main = dump.vpl_path.empty() ? dump.rom_path : dump.vpl_path;
            if (main.empty()) {
                return false;
            }
            dump.key = fs::path(main).filename().string() + " " + std::to_string(fs::file_size(main, ec));
            return true;
        }
    }

    bool emulator::install_device_if_needed(const std::string &firmware_dir) {
        std::error_code ec;
        if (!fs::is_directory(firmware_dir, ec)) {
            if (device_count() == 0) {
                LOG_INFO(FRONTEND_CMDLINE, "No firmware directory at {} - a device has to be installed before anything can run", firmware_dir);
            }
            return device_count() > 0;
        }

        // Every dump there is installed once, as a device of its own: one in
        // the firmware folder itself, and one in each folder inside it (the
        // N-Gage's and a Symbian^3 phone's side by side). The dumps already
        // installed are listed in installed.txt there, as telling a dump's
        // device apart takes unpacking it.
        std::vector<firmware_dump> dumps;
        {
            firmware_dump dump;
            if (find_dump(firmware_dir, dump)) {
                dumps.push_back(dump);
            }
            for (const auto &entry : fs::directory_iterator(firmware_dir, ec)) {
                firmware_dump sub;
                if (entry.is_directory(ec) && find_dump(entry.path(), sub)) {
                    dumps.push_back(sub);
                }
            }
        }

        if (dumps.empty()) {
            if (device_count() == 0) {
                LOG_INFO(FRONTEND_CMDLINE, "Nothing to install in {} - expected a firmware .vpl, or a .rom (with its .rpkg beside it)", firmware_dir);
            }
            return device_count() > 0;
        }

        const std::string list_path = eka2l1::add_path(firmware_dir, "installed.txt");
        std::set<std::string> installed;
        {
            std::ifstream list(list_path);
            for (std::string line; std::getline(list, line);) {
                if (!line.empty()) {
                    installed.insert(line);
                }
            }
        }

        device_manager *dvcmngr = symsys->get_device_manager();

        const eka2l1::host_path root_z = eka2l1::add_path(conf.storage, "drives/z/");
        const eka2l1::host_path roms = eka2l1::add_path(conf.storage, "roms/");

        eka2l1::common::create_directories(roms);

        const std::size_t had = device_count();
        bool listed_new = false;

        for (const firmware_dump &dump : dumps) {
            if (installed.count(dump.key)) {
                continue;
            }

            device_installation_error result = device_installation_general_failure;

            if (!dump.vpl_path.empty()) {
                LOG_INFO(FRONTEND_CMDLINE, "Installing device from {}", dump.vpl_path);
                // Drives shared between devices, as the Qt frontend's default
                result = eka2l1::install_firmware(dvcmngr, eka2l1::host_path{ dump.vpl_path }, conf.storage, roms, false,
                    [](const std::vector<std::string> &variants) -> int { return 0; }, nullptr, nullptr);
            } else {
                LOG_INFO(FRONTEND_CMDLINE, "Installing device from {}", dump.rom_path);
                result = eka2l1::loader::install_rom_with_optional_rpkg(dvcmngr, eka2l1::host_path{ dump.rom_path }, eka2l1::host_path{ dump.rpkg_path }, roms, root_z, false, nullptr, nullptr);
            }

            if ((result != device_installation_none) && (result != device_installation_already_exist)) {
                LOG_ERROR(FRONTEND_CMDLINE, "Device installation failed (error {})", static_cast<int>(result));
                continue;
            }

            LOG_INFO(FRONTEND_CMDLINE, "{}", (result == device_installation_none) ? "Device installed" : "Device was installed already");
            installed.insert(dump.key);
            listed_new = true;
        }

        if (listed_new) {
            std::ofstream list(list_path, std::ios::trunc);
            for (const std::string &key : installed) {
                list << key << '\n';
            }
        }

        if (device_count() == had) {
            return had > 0;
        }

        dvcmngr->save_devices();

        if (had == 0) {
            symsys->startup();
            symsys->set_device(0);
        } else if (choose_device) {
            // The device option lists the new one too, and names it if it was
            // chosen before it was installed
            conf.device = static_cast<int>(choose_device(dvcmngr->get_devices()));
            symsys->set_device(static_cast<std::uint8_t>(conf.device));
        }

        return true;
    }

    // The index: one line per package, "<uid> <size> <path>". Small, readable,
    // and repairable with a text editor when it inevitably goes stale.
    std::string emulator::index_path() const {
        return eka2l1::add_path(data_root_, "libretro-content.txt");
    }

    std::uint32_t emulator::remembered_uid(const std::string &path) const {
        std::ifstream index(index_path());
        if (!index.is_open()) {
            return 0;
        }

        const std::uintmax_t size = content_size(path);

        std::string line;
        while (std::getline(index, line)) {
            std::istringstream parts(line);
            std::uint32_t uid = 0;
            std::uintmax_t recorded_size = 0;
            std::string recorded_path;

            parts >> std::hex >> uid >> std::dec >> recorded_size;
            std::getline(parts, recorded_path);

            if (!recorded_path.empty() && (recorded_path.front() == ' ')) {
                recorded_path.erase(0, 1);
            }

            // The size guards against a file replaced in place - a different
            // build of the same game under the same name is a different thing.
            if ((recorded_path == path) && (recorded_size == size)) {
                return uid;
            }
        }

        return 0;
    }

    void emulator::remember_uid(const std::string &path, std::uint32_t uid) {
        const std::uintmax_t size = content_size(path);

        std::ofstream index(index_path(), std::ios::app);
        if (index.is_open()) {
            index << std::hex << uid << " " << std::dec << size << " " << path << "\n";
        }
    }

    bool emulator::launch_uid(std::uint32_t uid) {
        kernel_system *kern = symsys->get_kernel_system();
        if (!kern) {
            return false;
        }

        auto *alserv = reinterpret_cast<eka2l1::applist_server *>(
            kern->get_by_name<service::server>(get_app_list_server_name_by_epocver(kern->get_epoc_version())));

        if (!alserv) {
            LOG_ERROR(FRONTEND_CMDLINE, "The application list server is not up; cannot launch {:08x}", uid);
            return false;
        }

        apa_app_registry *reg = alserv->get_registration(uid);
        if (!reg) {
            // Not there when the list was read: a game card copied onto
            // drive E, for one, which the list read at boot may predate
            kern->lock();
            alserv->rescan_registries(symsys->get_io_system());
            kern->unlock();
            reg = alserv->get_registration(uid);
        }
        if (!reg) {
            // A package's UID is not always its application's (the N-Gage 2.0
            // client's package is 101f978e, issue #2): the application is one
            // of the package's executables, by its secure ID
            if (manager::packages *pkgmngr = symsys->get_packages()) {
                if (package::object *pkg = pkgmngr->package(uid)) {
                    for (const epoc::uid sid : pkg->sids) {
                        if ((reg = alserv->get_registration(sid)) != nullptr) {
                            LOG_INFO(FRONTEND_CMDLINE, "Package {:08x} starts application {:08x}", uid, sid);
                            break;
                        }
                    }
                }
            }
        }
        if (!reg) {
            LOG_ERROR(FRONTEND_CMDLINE, "No application registered with UID {:08x}", uid);
            return false;
        }

        epoc::apa::command_line cmdline;
        cmdline.launch_cmd_ = epoc::apa::command_create;

        kern->lock();
        const bool launched = alserv->launch_app(*reg, cmdline, nullptr, nullptr);
        kern->unlock();

        if (!launched) {
            LOG_ERROR(FRONTEND_CMDLINE, "Failed to launch UID {:08x}", uid);
        }

        return launched;
    }

    // An N-Gage 2.0 game (.n-gage) is not a package the installer takes: the
    // N-Gage application installs it from E:\n-gage, where the core copies it
    // before starting the application (issue #2). A .n-gage that is a SIS
    // after all (UID1 10201a7a, or a SIS v1's UID3 10000419) is installed
    // as one.
    static bool is_ngage2_game(const std::string &path) {
        if (lowercase_extension(path) != ".n-gage")
            return false;
        std::uint32_t uids[3] = {};
        if (is_uri(path)) {
            if (!libretro_vfs)
                return true;
            retro_vfs_file_handle *handle = libretro_vfs->open(path.c_str(), RETRO_VFS_FILE_ACCESS_READ, RETRO_VFS_FILE_ACCESS_HINT_NONE);
            if (!handle)
                return true;
            libretro_vfs->read(handle, uids, sizeof(uids));
            libretro_vfs->close(handle);
        } else {
            std::ifstream file(path, std::ios::binary);
            file.read(reinterpret_cast<char *>(uids), sizeof(uids));
        }
        return uids[0] != 0x10201A7A && uids[2] != 0x10000419;
    }

    // The N-Gage 2.0 application ("N-Gage", the 2.0 client)
    static constexpr std::uint32_t ngage2_app_uid = 0x20003B78;

    bool emulator::install_ngage2_and_launch(const std::string &path) {
        const std::string name = eka2l1::filename(path);
        if (name.empty() || name.find_first_of("<>:\"/\\|*?") != std::string::npos) {
            // Symbian's file server refuses these in a file name: the N-Gage
            // application would not find the file
            LOG_ERROR(FRONTEND_CMDLINE, "{}: rename it without < > : \" / \\ | * ?, the N-Gage application cannot read such a name", name);
            return false;
        }
        const eka2l1::host_path drive = symsys->get_device_drive_path(drive_e);
        if (drive.empty()) {
            LOG_ERROR(FRONTEND_CMDLINE, "No device, so no drive E to put {} on", name);
            return false;
        }
        const std::string dir = eka2l1::add_path(drive.utf8(), "n-gage/");
        eka2l1::common::create_directories(eka2l1::host_path{ dir });
        const std::string dest = eka2l1::add_path(dir, name);
        std::error_code ec;
        const std::uintmax_t size = content_size(path);
        if (!fs::exists(dest, ec) || fs::file_size(dest, ec) != size) {
            const bool copied = is_uri(path) ? copy_from_vfs(path, dest)
                                             : fs::copy_file(path, dest, fs::copy_options::overwrite_existing, ec);
            if (!copied) {
                LOG_ERROR(FRONTEND_CMDLINE, "Could not copy {} to drive E", name);
                fs::remove(dest, ec);
                return false;
            }
            LOG_INFO(FRONTEND_CMDLINE, "N-Gage 2.0 game {} copied to E:\\n-gage, for the N-Gage application to install", name);
        }
        if (!launch_uid(ngage2_app_uid)) {
            LOG_ERROR(FRONTEND_CMDLINE, "The N-Gage 2.0 application is not installed: load its .sis first, then the game");
            return false;
        }
        return true;
    }

    bool emulator::install_package_and_launch(const std::string &path) {
        if (const std::uint32_t known = remembered_uid(path); known != 0) {
            LOG_INFO(FRONTEND_CMDLINE, "Already installed as {:08x}", known);
            return launch_uid(known);
        }

        manager::packages *pkgmngr = symsys->get_packages();
        if (!pkgmngr) {
            return false;
        }

        // Which UID appeared is how the installed application is identified: a
        // package's UID cannot be read without installing it, so the set is
        // compared before and after.
        const std::vector<manager::uid> before = pkgmngr->installed_uids();
        const std::set<manager::uid> before_set(before.begin(), before.end());

        const drive_number install_drive = symsys->is_s80_device_active() ? drive_d : drive_e;

        LOG_INFO(FRONTEND_CMDLINE, "Installing {}", path);

        // The installer reads the package with the OS's file calls; one behind
        // a URI is copied out through the frontend's VFS first, into the
        // core's own folder, and the copy goes once it is installed - what was
        // installed is in the emulated drives by then.
        std::string source = path;
        if (is_uri(path)) {
            const std::string imports = eka2l1::add_path(data_root_, "libretro-import/");
            eka2l1::common::create_directories(eka2l1::host_path{ imports });
            std::string name = eka2l1::filename(path);
            if (name.empty())
                name = "package" + lowercase_extension(path);
            source = eka2l1::add_path(imports, name);
            if (!copy_from_vfs(path, source)) {
                std::error_code ec;
                fs::remove(source, ec);
                return false;
            }
        }

        const bool installed = symsys->install_package(eka2l1::host_path{ source }, install_drive) == 0;
        if (source != path) {
            std::error_code ec;
            fs::remove(source, ec);
        }
        if (!installed) {
            LOG_ERROR(FRONTEND_CMDLINE, "Installation failed for {}", path);
            return false;
        }

        std::uint32_t installed_uid = 0;
        for (const manager::uid uid : pkgmngr->installed_uids()) {
            if (before_set.find(uid) == before_set.end()) {
                installed_uid = uid;
                break;
            }
        }

        if (installed_uid == 0) {
            LOG_ERROR(FRONTEND_CMDLINE, "The package installed but registered no new application");
            return false;
        }

        LOG_INFO(FRONTEND_CMDLINE, "Installed as {:08x}", installed_uid);
        remember_uid(path, installed_uid);

        return launch_uid(installed_uid);
    }

    bool emulator::prepare_game_card(const std::string &path) {
        if (!symsys || is_uri(path) || !is_game_card(path)) {
            return false;
        }
        if (remembered_uid(path) != 0) {
            return true;
        }

        const std::vector<std::string> folders = game_card_app_folders(path);
        if (folders.empty()) {
            LOG_ERROR(FRONTEND_CMDLINE, "{} holds no system\\apps\\<game>\\<game>.app: not an N-Gage game card", path);
            return false;
        }

        LOG_INFO(FRONTEND_CMDLINE, "Copying the game card {} onto drive E", path);
        const ngage_game_card_install_error err = symsys->install_ngage_game_card(eka2l1::host_path{ path }, [](std::string name) {
            LOG_INFO(FRONTEND_CMDLINE, "Game card: {}", name);
        });
        if (err != ngage_game_card_install_success) {
            LOG_ERROR(FRONTEND_CMDLINE, "The game card could not be installed (error {})", static_cast<int>(err));
            return false;
        }

        // The folder that runs is the one left with its registration (.aif);
        // the application's UID is the third UID of its image's header
        const eka2l1::host_path drive_e = eka2l1::add_path(conf.storage, "/drives/e/");
        // (and one with an application UID: a stub such as Tony Hawk's "tony"
        // has an .aif and an .app that names none)
        std::string folder;
        std::uint32_t uids[3] = {};
        for (const std::string &candidate : folders) {
            const eka2l1::host_path aif = common::resolve_case_insensitive_path(drive_e, eka2l1::guest_path::from_utf8("system/apps/" + candidate + "/" + candidate + ".aif"));
            const eka2l1::host_path app = common::resolve_case_insensitive_path(drive_e, eka2l1::guest_path::from_utf8("system/apps/" + candidate + "/" + candidate + ".app"));
            std::ifstream image(app.utf8(), std::ios::binary);
            std::uint32_t read_uids[3] = {};
            if (common::exists(aif) && image.read(reinterpret_cast<char *>(read_uids), sizeof(read_uids)) && (read_uids[2] != 0)) {
                folder = candidate;
                std::copy(read_uids, read_uids + 3, uids);
                break;
            }
        }
        if (folder.empty()) {
            LOG_ERROR(FRONTEND_CMDLINE, "The game card was copied, but none of its applications is registered");
            return false;
        }

        LOG_INFO(FRONTEND_CMDLINE, "Game card installed: {} ({:08x})", folder, uids[2]);
        remember_uid(path, uids[2]);
        return true;
    }

    namespace {
        // The first three words of a file: a SIS's UIDs
        bool read_uids(const std::string &path, std::uint32_t (&uids)[3]) {
            if (is_uri(path)) {
                if (!libretro_vfs)
                    return false;
                retro_vfs_file_handle *handle = libretro_vfs->open(path.c_str(), RETRO_VFS_FILE_ACCESS_READ, RETRO_VFS_FILE_ACCESS_HINT_NONE);
                if (!handle)
                    return false;
                const std::int64_t got = libretro_vfs->read(handle, uids, sizeof(uids));
                libretro_vfs->close(handle);
                return got == static_cast<std::int64_t>(sizeof(uids));
            }
            std::ifstream file(path, std::ios::binary);
            return static_cast<bool>(file.read(reinterpret_cast<char *>(uids), sizeof(uids)));
        }

        enum class content_platform { unknown, eka1, s60v3, s60v5, symbian3 };

        // The S60 platforms a SISX package names among its prerequisites
        // decide between an S60v3 phone and a later one: a game made only for
        // the 5th edition or Symbian^3 does not install on 3rd edition
        content_platform sisx_platform(const std::string &path) {
            if (is_uri(path))
                return content_platform::s60v3;
            bool v3 = false, v5 = false, sym3 = false;
            try {
                const loader::sis_contents contents = loader::parse_sis(eka2l1::host_path{ path }, false);
                for (const auto &field : contents.controller.prerequisites.dependencies.fields) {
                    if (!field || (field->type != loader::sis_field_type::SISDependency))
                        continue;
                    const auto *dep = static_cast<const loader::sis_dependency *>(field.get());
                    switch (dep->uid.uid) {
                    case 0x101F7961: // S60 3rd Edition
                    case 0x102032BE: // Feature Pack 1
                    case 0x102752AE: // Feature Pack 2
                        v3 = true;
                        break;
                    case 0x1028315F: // S60 5th Edition (Symbian^1)
                        v5 = true;
                        break;
                    case 0x20022E6D: // Symbian^3
                    case 0x20029A73: // Symbian Anna
                    case 0x2003A678: // Nokia Belle
                        sym3 = true;
                        break;
                    default:
                        break;
                    }
                }
            } catch (...) {
                return content_platform::s60v3;
            }
            if (v3 || (!v5 && !sym3))
                return content_platform::s60v3;
            return v5 ? content_platform::s60v5 : content_platform::symbian3;
        }

        content_platform platform_of(const std::string &path) {
            if (is_ngage2_game(path))
                return content_platform::s60v3;
            if (is_package(path)) {
                std::uint32_t uids[3] = {};
                if (!read_uids(path, uids))
                    return content_platform::unknown;
                // SISX (Symbian 9) begins with 10201a7a; a SIS v1's third UID
                // is 10000419
                if (uids[0] == 0x10201A7A)
                    return sisx_platform(path);
                if (uids[2] == 0x10000419)
                    return content_platform::eka1;
                return content_platform::unknown;
            }
            if (!is_uri(path) && is_game_card(path))
                return content_platform::eka1;
            return content_platform::unknown;
        }

        int device_score(const device &dvc, content_platform want) {
            if (want == content_platform::eka1) {
                if (!is_epocver_eka1(dvc.ver))
                    return 0;
                int score = (dvc.ver == epocver::epoc6) ? 2 : 1;
                if (dvc.model.find("N-Gage") != std::string::npos)
                    score += 1;
                return score;
            }
            if (want == content_platform::symbian3) {
                switch (dvc.ver) {
                case epocver::epoc10:
                    return 3;
                case epocver::epoc95:
                    return 2;
                default:
                    return 0;
                }
            }
            if (want == content_platform::s60v5) {
                switch (dvc.ver) {
                case epocver::epoc94:
                    return 3;
                case epocver::epoc95:
                case epocver::epoc10:
                    return 2;
                default:
                    return 0;
                }
            }
            switch (dvc.ver) {
            case epocver::epoc93fp1:
                return 3;
            case epocver::epoc91:
            case epocver::epoc93fp2:
                return 2;
            case epocver::epoc94:
            case epocver::epoc95:
            case epocver::epoc10:
                return 1;
            default:
                return 0;
            }
        }
    }

    void emulator::pick_device_for(const std::string &path) {
        if (!symsys)
            return;
        const content_platform want = platform_of(path);
        if (want == content_platform::unknown)
            return;
        device_manager *dvcmngr = symsys->get_device_manager();
        const auto &devices = dvcmngr->get_devices();
        const device *current = dvcmngr->get_current();
        int best_score = 0;
        std::size_t best = 0;
        for (std::size_t i = 0; i < devices.size(); i++) {
            const int score = device_score(devices[i], want);
            if (score > best_score) {
                best_score = score;
                best = i;
            }
        }
        if (best_score == 0) {
            const char *what = (want == content_platform::eka1) ? "N-Gage 1.0 / Symbian 6-8"
                : (want == content_platform::s60v5)             ? "S60v5"
                : (want == content_platform::symbian3)          ? "Symbian^3"
                                                                : "S60v3 / Symbian 9";
            LOG_WARN(FRONTEND_CMDLINE, "Device Automatic: no installed device runs {} content, keeping the current one", what);
            return;
        }
        if (current && (device_score(*current, want) == best_score))
            return;
        if (symsys->set_device(static_cast<std::uint8_t>(best))) {
            conf.device = static_cast<int>(best);
            LOG_INFO(FRONTEND_CMDLINE, "Device Automatic: {} ({})", devices[best].model, devices[best].firmware_code);
        }
    }

    bool emulator::load_content(const std::string &path) {
        if (!symsys) {
            return false;
        }

        if (is_game_card(path) && !is_uri(path)) {
            const std::uint32_t uid = remembered_uid(path);
            if (uid == 0) {
                LOG_ERROR(FRONTEND_CMDLINE, "{} is not an installed game card", path);
                return false;
            }
            return launch_uid(uid);
        }

        if (is_ngage2_game(path)) {
            return install_ngage2_and_launch(path);
        }
        if (is_package(path)) {
            return install_package_and_launch(path);
        }

        // Otherwise a shortcut: a text file naming what is already installed.
        std::string text;
        if (is_uri(path) ? !read_from_vfs(path, text) : ![&] {
                std::ifstream file(path);
                if (!file.is_open())
                    return false;
                text.assign(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
                return true;
            }()) {
            LOG_ERROR(FRONTEND_CMDLINE, "Cannot open {}", path);
            return false;
        }
        std::istringstream shortcut(text);

        std::string line;
        while (std::getline(shortcut, line)) {
            const std::size_t colon = line.find(':');
            if (colon == std::string::npos) {
                continue;
            }

            std::string key = line.substr(0, colon);
            std::string value = line.substr(colon + 1);

            key.erase(std::remove_if(key.begin(), key.end(), ::isspace), key.end());
            value.erase(std::remove_if(value.begin(), value.end(), ::isspace), value.end());

            if (key != "uid") {
                continue;
            }

            const std::uint32_t uid = static_cast<std::uint32_t>(std::strtoul(value.c_str(), nullptr, 0));
            if (uid == 0) {
                LOG_ERROR(FRONTEND_CMDLINE, "{} names an unreadable UID: {}", path, value);
                return false;
            }

            return launch_uid(uid);
        }

        LOG_ERROR(FRONTEND_CMDLINE, "{} is neither a package nor a shortcut naming a uid", path);
        return false;
    }
}
