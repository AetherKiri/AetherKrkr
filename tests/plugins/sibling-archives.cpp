#include <catch2/catch_test_macros.hpp>
#include <archive.h>
#include <archive_entry.h>

#include "BinaryStream.h"
#include "StorageIntf.h"
#include "SysInitIntf.h"

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace {
using Bytes = std::vector<unsigned char>;

void integer(Bytes &bytes, std::uint64_t value, unsigned width) {
    for(unsigned i = 0; i < width; ++i)
        bytes.push_back(static_cast<unsigned char>(value >> (i * 8)));
}

void chunk(Bytes &bytes, const char *tag, const Bytes &body) {
    bytes.insert(bytes.end(), tag, tag + 4);
    integer(bytes, body.size(), 8);
    bytes.insert(bytes.end(), body.begin(), body.end());
}

class ArchiveProject {
public:
    ArchiveProject()
        : previousProject_(TVPProjectDir),
          previousDirectory_(TVPNormalizeStorageName(TJS_W("./"))) {
        path_ = std::filesystem::temp_directory_path() /
                ("aether-archives-" + std::to_string(
                    std::chrono::steady_clock::now().time_since_epoch().count()));
        std::filesystem::create_directories(path_);
        root_ = TVPNormalizeStorageName(ttstr(path_.string() + "/"));
    }

    ~ArchiveProject() {
        TVPBoostAutoMountPaths();
        for(const auto &name : archives_) {
            TVPRemoveAutoPath(root_ + ttstr(name) + TJS_W(">"));
            TVPRemoveAutoPath(root_ + ttstr(name) + TJS_W(">system/"));
        }
        TVPProjectDir = previousProject_;
        TVPSetCurrentDirectory(previousDirectory_);
        TVPClearStorageCaches();
        TVPClearArchiveCache();
        std::error_code error;
        std::filesystem::remove_all(path_, error);
    }

    void archive(const char *name,
                 const std::vector<std::pair<std::string, std::string>> &files) {
        Bytes output{'X', 'P', '3', '\r', '\n', ' ', '\n', 0x1a, 0x8b, 0x67, 1};
        integer(output, 0, 8);
        Bytes index;
        for(const auto &file : files) {
            const auto offset = output.size();
            output.insert(output.end(), file.second.begin(), file.second.end());
            Bytes info, segments, checksum, record;
            integer(info, 0, 4);
            integer(info, file.second.size(), 8);
            integer(info, file.second.size(), 8);
            integer(info, file.first.size(), 2);
            for(unsigned char ch : file.first)
                integer(info, ch, 2);
            integer(segments, 0, 4);
            integer(segments, offset, 8);
            integer(segments, file.second.size(), 8);
            integer(segments, file.second.size(), 8);
            integer(checksum, 0, 4);
            chunk(record, "info", info);
            chunk(record, "segm", segments);
            chunk(record, "adlr", checksum);
            chunk(index, "File", record);
        }
        const std::uint64_t indexOffset = output.size();
        for(unsigned i = 0; i < 8; ++i)
            output[11 + i] = static_cast<unsigned char>(indexOffset >> (i * 8));
        output.push_back(0);
        integer(output, index.size(), 8);
        output.insert(output.end(), index.begin(), index.end());
        std::ofstream stream(path_ / name, std::ios::binary);
        stream.write(reinterpret_cast<const char *>(output.data()), output.size());
        REQUIRE(stream.good());
        archives_.emplace_back(name);
    }

    void sevenZip(const char *name,
                  const std::vector<std::pair<std::string, std::string>> &files) {
        std::unique_ptr<struct archive, decltype(&archive_write_free)> writer(
            archive_write_new(), archive_write_free);
        REQUIRE(writer);
        REQUIRE(archive_write_set_format_7zip(writer.get()) == ARCHIVE_OK);
        REQUIRE(archive_write_set_format_option(writer.get(), "7zip", "compression", "copy") == ARCHIVE_OK);
        REQUIRE(archive_write_open_filename(writer.get(), (path_ / name).string().c_str()) == ARCHIVE_OK);
        for(const auto &[path, data] : files) {
            std::unique_ptr<archive_entry, decltype(&archive_entry_free)> entry(
                archive_entry_new(), archive_entry_free);
            REQUIRE(entry);
            archive_entry_set_pathname(entry.get(), path.c_str());
            archive_entry_set_filetype(entry.get(), AE_IFREG);
            archive_entry_set_perm(entry.get(), 0644);
            archive_entry_set_size(entry.get(), data.size());
            REQUIRE(archive_write_header(writer.get(), entry.get()) == ARCHIVE_OK);
            REQUIRE(archive_write_data(writer.get(), data.data(), data.size()) ==
                    static_cast<la_ssize_t>(data.size()));
        }
        REQUIRE(archive_write_close(writer.get()) == ARCHIVE_OK);
        archives_.emplace_back(name);
    }

    void select(const char *name) {
        TVPProjectDir = root_;
        if(*name)
            TVPProjectDir += ttstr(name) + TJS_W(">");
        TVPSetCurrentDirectory(TVPProjectDir);
        TVPClearStorageCaches();
        TVPAutoMountSiblingXP3Archives();
    }

    void loose(const char *name, const std::string &content) {
        const auto file = path_ / name;
        std::filesystem::create_directories(file.parent_path());
        std::ofstream output(file, std::ios::binary);
        output << content;
        REQUIRE(output.good());
    }

    ttstr storage(const char *name) const { return root_ + ttstr(name); }

    std::string read(const tjs_char *name) {
        std::unique_ptr<tTJSBinaryStream> stream(TVPCreateStream(name));
        std::string value(stream->GetSize(), '\0');
        stream->ReadBuffer(value.data(), value.size());
        return value;
    }

private:
    ttstr previousProject_, previousDirectory_, root_;
    std::filesystem::path path_;
    std::vector<std::string> archives_;
};
} // namespace

TEST_CASE("a selected patch can start a renamed 7z project", "[storage][startup]") {
    ArchiveProject project;
    project.sevenZip("data.BIN", {{"Startup.tjs", "startup"},
                                  {"system/initialize.tjs", "framework"},
                                  {"translated.txt", "base"}});
    project.archive("patch.xp3", {{"translated.txt", "patch"}});
    project.sevenZip("unrelated.dat", {{"system/startup.tjs", "nested"},
                                        {"unrelated.txt", "unrelated"}});
    SECTION("existing library entry") { project.select("patch.xp3"); }
    SECTION("directory entry") { project.select(""); }

    TVPBoostAutoMountPaths();
    CHECK(project.read(TJS_W("startup.tjs")) == "startup");
    CHECK(project.read(TJS_W("system/initialize.tjs")) == "framework");
    CHECK(project.read(TJS_W("translated.txt")) == "patch");
    CHECK(TVPGetPlacedPath(TJS_W("unrelated.txt")).IsEmpty());
}

TEST_CASE("app directory script probes distinguish automatic and explicit paths",
          "[storage][startup]") {
    ArchiveProject project;
    project.archive("data.xp3", {{"startup.tjs", "startup"},
                                 {"system/helper.tjs", "framework"},
                                 {"system/installed.tjs", "packaged"},
                                 {"system/asset.txt", "asset"}});
    project.archive("patch.xp3", {{"system/extra.tjs", "extra"}});
    project.loose("installed.tjs", "installed");
    SECTION("archive project") { project.select("data.xp3"); }
    SECTION("directory project") { project.select(""); }

    const ttstr probe = TVPGetAppPath() + TJS_W("Helper.tjs");
    CHECK_FALSE(TVPIsExistentStorage(probe));
    CHECK(project.read(TJS_W("Helper.tjs")) == "framework");
    CHECK(project.read(TJS_W("system/helper.tjs")) == "framework");
    CHECK(TVPGetPlacedPath(probe).IsEmpty());
    CHECK(project.read(project.storage("installed.tjs").c_str()) == "installed");
    CHECK(project.read(project.storage("asset.txt").c_str()) == "asset");

    // Explicit registration during startup must invalidate the cached miss.
    const ttstr system = project.storage("data.xp3>system/");
    TVPAddAutoPath(system);
    CHECK(project.read(probe.c_str()) == "framework");
    TVPBoostAutoMountPaths();
    CHECK_FALSE(TVPIsExistentStorage(project.storage("extra.tjs")));
    TVPRemoveAutoPath(system);
    CHECK_FALSE(TVPIsExistentStorage(probe));
}

TEST_CASE("app script path order follows registration across patch boosts",
          "[storage][startup]") {
    ArchiveProject project;
    project.archive("data.xp3", {{"startup.tjs", "startup"},
                                 {"system/helper.tjs", "framework"}});
    project.archive("patch.xp3", {{"system/helper.tjs", "patch"}});
    project.select("data.xp3");
    const ttstr probe = project.storage("helper.tjs");
    const ttstr patch = project.storage("patch.xp3>system/");
    const ttstr framework = project.storage("data.xp3>system/");
    TVPAddAutoPath(patch);
    TVPAddAutoPath(framework);
    CHECK(project.read(probe.c_str()) == "framework");
    TVPAddAutoPath(patch);
    CHECK(project.read(probe.c_str()) == "framework");
    TVPBoostAutoMountPaths();
    CHECK(project.read(probe.c_str()) == "framework");
    CHECK(project.read(TJS_W("helper.tjs")) == "patch");
    TVPRemoveAutoPath(framework);
    CHECK(project.read(probe.c_str()) == "patch");
}

TEST_CASE("loose KAG Project translations override archive-qualified resources",
          "[storage][startup]") {
    ArchiveProject project;
    project.archive("data.xp3", {{"system/Config.tjs", "original config"},
                                 {"scenario/first.ks", "original script"},
                                 {"scenario/scene.ks.scn", "original scene"},
                                 {"unchanged.txt", "original asset"}});
    project.loose("Project/Config.tjs", "translated config");
    project.loose("Project/first.ks", "translated entry");
    project.loose("Project/scene.ks.scn", "translated scene");
    project.select("data.xp3");
    CHECK(project.read(TJS_W("system/Config.tjs")) == "translated config");
    CHECK(project.read(TJS_W("first.ks")) == "translated entry");
    CHECK(project.read(project.storage("data.xp3>scenario/scene.ks.scn").c_str()) ==
          "translated scene");
    CHECK(project.read(TJS_W("unchanged.txt")) == "original asset");
    // Resolving the override's own path must terminate without recursion.
    CHECK(project.read(project.storage("Project/first.ks").c_str()) ==
          "translated entry");

    struct RestoreDataPath {
        ttstr previous = TVPDataPath;
        ~RestoreDataPath() { TVPDataPath = previous; }
    } restore;
    TVPDataPath = project.storage("savedata/");
    project.loose("savedata/first.ks", "saved data");
    CHECK(project.read(project.storage("savedata/first.ks").c_str()) == "saved data");

    ArchiveProject next;
    next.archive("data.xp3", {{"first.ks", "next game"}});
    // An unrelated Project directory is insufficient to enable overrides.
    next.loose("Project/first.ks", "not a translation");
    next.select("data.xp3");
    CHECK(next.read(TJS_W("first.ks")) == "next game");
}

TEST_CASE("renamed XP3 siblings expose startup and preserve patch overlays",
          "[storage][startup]") {
    ArchiveProject project;
    project.archive("data.bin", {{"startup.tjs", "startup"},
                                 {"system/initialize.tjs", "framework"},
                                 {"translated.txt", "base"}});
    project.archive("assets.DAT", {{"asset.txt", "renamed asset"}});
    project.archive("patch.xp3", {{"translated.txt", "patch"}});
    project.archive("patch2.xp3", {{"translated.txt", "patch2"}});

    // An explicit project archive remains the current directory, whose
    // direct files take precedence over auto paths. Directory launches use
    // the normal numbered-patch order instead.
    std::string expected;
    SECTION("directory entry") {
        project.select("");
        expected = "patch2";
    }
    SECTION("selected patch entry") {
        project.select("patch.xp3");
        expected = "patch";
    }
    SECTION("selected renamed base entry") {
        project.select("data.bin");
        expected = "base";
    }

    CHECK(project.read(TJS_W("startup.tjs")) == "startup");
    CHECK(project.read(TJS_W("system/initialize.tjs")) == "framework");
    CHECK(project.read(TJS_W("asset.txt")) == "renamed asset");
    CHECK(project.read(TJS_W("translated.txt")) == expected);
    TVPBoostAutoMountPaths();
    CHECK(project.read(TJS_W("translated.txt")) == expected);
}
