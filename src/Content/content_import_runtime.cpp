#include "content_import_runtime.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <fstream>
#include <sstream>
#include <system_error>
#include <thread>
#include "src/Net/sha256.h"
#include "src/Net/zip_reader.h"
#include "src/Video/child_process.h"

#ifndef _WIN32
#include <sys/stat.h>
#endif

namespace band3::content_import {

namespace fs = std::filesystem;

namespace {

constexpr std::string_view kReadyMarker = ".ready";
constexpr std::string_view kBootstrapCode =
    "import os, sys; "
    "d = os.path.dirname(os.path.abspath(sys.executable)); "
    "\nfor _ in range(4):\n"
    " sp = os.path.join(d, 'site-packages')\n"
    " if os.path.isdir(sp):\n"
    "  sys.path.insert(0, sp); break\n"
    " d = os.path.dirname(d)\n"
    "sys.path.insert(0, sys.argv[1]); "
    "from content_import.runner import main; "
    "sys.exit(main(sys.argv[2:]))";

std::string PathToUtf8(const fs::path& p) {
    const auto u8 = p.u8string();
    return std::string(reinterpret_cast<const char*>(u8.data()), u8.size());
}

fs::path PathFromUtf8(std::string_view s) {
    return fs::path(std::u8string(reinterpret_cast<const char8_t*>(s.data()), s.size()));
}

std::string LowerAscii(std::string_view s) {
    std::string out(s);
    for (char& c : out) {
        if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
    }
    return out;
}

std::string ComputeLockHash(const RuntimeArtifact& a) {
    // Stable 12-hex lock hash covering platform, version, Python archive, and
    // every pinned wheel so upgrading wheels automatically replaces old runtimes.
    std::string spec = a.platform + "|" + a.python_version + "|" + a.sha256 + "|" +
                       std::to_string(a.size) + "|wheels:";
    for (const auto& w : a.wheels) {
        spec += w.name + "=" + w.sha256 + ":" + std::to_string(w.size) + ";";
    }
    return band3::net::Sha256Hex(spec).substr(0, 12);
}

bool IsSafeArchiveRelPath(std::string_view entry) {
    if (entry.empty()) return false;
    if (entry.front() == '/' || entry.front() == '\\') return false;
    if (entry.find('\\') != std::string_view::npos) return false;
    if (entry.find(':') != std::string_view::npos) return false;
    if (entry.find('\0') != std::string_view::npos) return false;

    size_t start = 0;
    while (start <= entry.size()) {
        const size_t slash = entry.find('/', start);
        const std::string_view part =
            slash == std::string_view::npos ? entry.substr(start) : entry.substr(start, slash - start);
        if (part.empty() || part == "." || part == "..") return false;
        if (slash == std::string_view::npos) break;
        start = slash + 1;
    }
    return true;
}

std::string ExtractZipToDir(const fs::path& zip_path, const fs::path& dest_dir) {
    std::ifstream in(zip_path, std::ios::binary);
    if (!in) return "Could not open runtime archive: " + PathToUtf8(zip_path);
    std::ostringstream ss;
    ss << in.rdbuf();
    if (!in && !in.eof()) return "Could not read runtime archive: " + PathToUtf8(zip_path);
    const std::string bytes = ss.str();

    std::string zip_err;
    const auto entries = band3::zip::List(bytes, &zip_err);
    if (!entries) return "Invalid runtime zip: " + zip_err;

    std::error_code ec;
    fs::create_directories(dest_dir, ec);
    if (ec) return "Could not create runtime folder: " + ec.message();

    for (const auto& entry : *entries) {
        if (entry.name.empty() || entry.name.back() == '/') continue;
        if (!IsSafeArchiveRelPath(entry.name)) {
            return "Unsafe path in runtime archive: " + entry.name;
        }
        const auto data = band3::zip::Extract(bytes, entry, &zip_err);
        if (!data) return "Could not unpack " + entry.name + ": " + zip_err;

        const fs::path out_path = dest_dir / PathFromUtf8(entry.name);
        fs::create_directories(out_path.parent_path(), ec);
        if (ec) return "Could not create folder for " + entry.name + ": " + ec.message();

        std::ofstream out(out_path, std::ios::binary | std::ios::trunc);
        if (!out) return "Could not write " + entry.name;
        out.write(data->data(), std::streamsize(data->size()));
        if (!out) return "Could not finish writing " + entry.name;
        out.close();

#ifndef _WIN32
        if (entry.unix_mode && ((*entry.unix_mode) & 0111) != 0) {
            (void)chmod(out_path.c_str(), mode_t((*entry.unix_mode) & 0777));
        }
#endif
    }
    return {};
}

std::string ExtractTarGzToDir(const fs::path& tar_path, const fs::path& dest_dir) {
    std::error_code ec;
    fs::create_directories(dest_dir, ec);
    if (ec) return "Could not create runtime folder: " + ec.message();

    std::string last_line;
    const auto res = band3::video::RunProcess(
        "tar",
        {"-xzf", PathToUtf8(tar_path), "-C", PathToUtf8(dest_dir)},
        [&](std::string_view line) {
            if (!line.empty()) last_line = std::string(line);
        });
    if (!res.started) return "Could not start tar to unpack Python runtime: " + res.error;
    if (res.exit_code != 0) {
        return "Could not unpack Python runtime (tar exit " + std::to_string(res.exit_code) +
               (last_line.empty() ? ")" : "): " + last_line);
    }
    return {};
}

}  // namespace

std::optional<RuntimeArtifact> PinnedRuntimeForPlatform(std::string_view platform) {
    if (platform == "win-amd64") {
        RuntimeArtifact a;
        a.platform = "win-amd64";
        a.python_version = "3.11.9";
        a.archive_kind = "zip";
        a.name = "python-3.11.9-embed-amd64.zip";
        a.source = "python.org and PyPI";
        a.url = "https://www.python.org/ftp/python/3.11.9/python-3.11.9-embed-amd64.zip";
        a.sha256 = "009d6bf7e3b2ddca3d784fa09f90fe54336d5b60f0e0f305c37f400bf83cfd3b";
        a.size = 11249023;
        a.python_rel = "python.exe";
        a.wheels.push_back(RuntimeWheel{
            "numpy-2.1.3-cp311-cp311-win_amd64.whl",
            "https://files.pythonhosted.org/packages/1e/48/"
            "a9a4b538e28f854bfb62e1dea3c8fea12e90216a276c7777ae5345ff29a7/"
            "numpy-2.1.3-cp311-cp311-win_amd64.whl",
            "d89dd2b6da69c4fff5e39c28a382199ddedc3a5be5390115608345dec660b9e2",
            12869487,
        });
        a.wheels.push_back(RuntimeWheel{
            "pillow-13.0.0-cp311-cp311-win_amd64.whl",
            "https://files.pythonhosted.org/packages/7d/f6/"
            "6e2d96413e4c9dbec12ea584d9e646d602877d4cce3ea669099f959deac6/"
            "pillow-13.0.0-cp311-cp311-win_amd64.whl",
            "d7710eb676e9bb68965cb045be0d333b4c0d7f9dfbaa7fbf121385b1588683d3",
            7278471,
        });
        a.wheels.push_back(RuntimeWheel{
            "embreex-4.4.0.post1-cp311-cp311-win_amd64.whl",
            "https://files.pythonhosted.org/packages/f7/c1/"
            "ed524ec57b4e621932da5b10ffea7a67b43ba1fdc6f4648154f0258ff601/"
            "embreex-4.4.0.post1-cp311-cp311-win_amd64.whl",
            "3df27becf6a12b59f5a469bc5271622e26387d52a15880edd29aa564246e7176",
            13124357,
        });
        a.wheels.push_back(RuntimeWheel{
            "soundfile-0.14.0-py2.py3-none-win_amd64.whl",
            "https://files.pythonhosted.org/packages/ed/97/"
            "b39c18ac1df45e755ca22b8b00e872929da5d107998a207a5e4ac831bfda/"
            "soundfile-0.14.0-py2.py3-none-win_amd64.whl",
            "299491d3499460fb1b74bb4bd78b57ffc2d243a5fafa7b6ec1b264875c78453e",
            1021480,
        });
        a.wheels.push_back(RuntimeWheel{
            "cffi-2.1.1-cp311-cp311-win_amd64.whl",
            "https://files.pythonhosted.org/packages/73/c0/"
            "77ba02423c2f7d7091143c45cd49e0e6575c4c1967394bb542bd923a9b74/"
            "cffi-2.1.1-cp311-cp311-win_amd64.whl",
            "42f6930c31dc7f50732c9ae793c2786c7b6b044195967bbdde40bb9be81c4cc0",
            185096,
        });
        a.wheels.push_back(RuntimeWheel{
            "pycparser-3.12-py3-none-any.whl",
            "https://files.pythonhosted.org/packages/b6/ae/"
            "315bbeee126a769cbde43cf4908acb4b40408d8bf8bbf334dd7368d8dadf/"
            "pycparser-3.12-py3-none-any.whl",
            "a076f3f489b39b43ed13563a1dafe42447445bec2e294154ec5c57fcdda4c85e",
            62600,
        });
        // soundfile imports typing_extensions' Self
        a.wheels.push_back(RuntimeWheel{
            "typing_extensions-4.15.0-py3-none-any.whl",
            "https://files.pythonhosted.org/packages/18/67/"
            "36e9267722cc04a6b9f15c7f3441c2363321a3ea07da7ae0c0707beb2a9c/"
            "typing_extensions-4.15.0-py3-none-any.whl",
            "f0fa19c6845758ab08074a0cfa8b7aecb71c999ca73d62883bc25cc018c4e548",
            44614,
        });
        a.lock_hash = ComputeLockHash(a);
        return a;
    }
    if (platform == "linux-amd64") {
        RuntimeArtifact a;
        a.platform = "linux-amd64";
        a.python_version = "3.11.10";
        a.archive_kind = "tar.gz";
        a.name = "cpython-3.11.10+20241016-x86_64-unknown-linux-gnu-install_only_stripped.tar.gz";
        a.source = "github.com/astral-sh/python-build-standalone and PyPI";
        a.url =
            "https://github.com/astral-sh/python-build-standalone/releases/download/20241016/"
            "cpython-3.11.10%2B20241016-x86_64-unknown-linux-gnu-install_only_stripped.tar.gz";
        a.sha256 = "03f15e19e2452641b6375b59ba094ff6cf2fc118315d24a6ca63ce60e4d4a6e0";
        a.size = 21205300;
        a.python_rel = "python/bin/python3";
        a.wheels.push_back(RuntimeWheel{
            "numpy-2.1.3-cp311-cp311-manylinux_2_17_x86_64.manylinux2014_x86_64.whl",
            "https://files.pythonhosted.org/packages/7a/f0/"
            "80811e836484262b236c684a75dfc4ba0424bc670e765afaa911468d9f39/"
            "numpy-2.1.3-cp311-cp311-manylinux_2_17_x86_64.manylinux2014_x86_64.whl",
            "bc6f24b3d1ecc1eebfbf5d6051faa49af40b03be1aaa781ebdadcbc090b4539b",
            16339644,
        });
        a.wheels.push_back(RuntimeWheel{
            "pillow-13.0.0-cp311-cp311-manylinux_2_27_x86_64.manylinux_2_28_x86_64.whl",
            "https://files.pythonhosted.org/packages/36/46/"
            "f509b74787f40ce0627501089d630b2c741b63b244c1f40b640b3b01e181/"
            "pillow-13.0.0-cp311-cp311-manylinux_2_27_x86_64.manylinux_2_28_x86_64.whl",
            "a625df9a2a5597fa5e5266e01aefc82604bb85d291e3547981e863560d75da6c",
            7140667,
        });
        a.wheels.push_back(RuntimeWheel{
            "embreex-4.4.0.post1-cp311-cp311-manylinux_2_27_x86_64.manylinux_2_28_x86_64.whl",
            "https://files.pythonhosted.org/packages/26/60/"
            "3d959f55100ce829620c132cc5c5413e71d2fbcc2ffdede251c269a5a9ef/"
            "embreex-4.4.0.post1-cp311-cp311-manylinux_2_27_x86_64.manylinux_2_28_x86_64.whl",
            "2cd0f7d5c6342e6247e31f700761689cae7829454d8c6de0c41e62124a023e1f",
            14540499,
        });
        a.wheels.push_back(RuntimeWheel{
            "soundfile-0.14.0-py2.py3-none-manylinux_2_28_x86_64.whl",
            "https://files.pythonhosted.org/packages/7b/a2/"
            "70fd4432b924684c372df8b0a45708c36c057ef3596c9eb53e0a806b980b/"
            "soundfile-0.14.0-py2.py3-none-manylinux_2_28_x86_64.whl",
            "1e38bac1853412871318e82a1ba69a8be677619b56025bbfcccdb41b6cafe82d",
            1315963,
        });
        a.wheels.push_back(RuntimeWheel{
            "cffi-2.1.1-cp311-cp311-manylinux2014_x86_64.manylinux_2_17_x86_64.whl",
            "https://files.pythonhosted.org/packages/f7/a4/"
            "4399daaf8f7dfee9d7c3327fdb0426ee041cc63edc358b93911ceb2bfc7a/"
            "cffi-2.1.1-cp311-cp311-manylinux2014_x86_64.manylinux_2_17_x86_64.whl",
            "34e261f78cb6ceaaa36f42f2613f4380d94d9c759a9c73c769ee6e0247364632",
            217807,
        });
        a.wheels.push_back(RuntimeWheel{
            "pycparser-3.12-py3-none-any.whl",
            "https://files.pythonhosted.org/packages/b6/ae/"
            "315bbeee126a769cbde43cf4908acb4b40408d8bf8bbf334dd7368d8dadf/"
            "pycparser-3.12-py3-none-any.whl",
            "a076f3f489b39b43ed13563a1dafe42447445bec2e294154ec5c57fcdda4c85e",
            62600,
        });
        // soundfile imports typing_extensions' Self
        a.wheels.push_back(RuntimeWheel{
            "typing_extensions-4.15.0-py3-none-any.whl",
            "https://files.pythonhosted.org/packages/18/67/"
            "36e9267722cc04a6b9f15c7f3441c2363321a3ea07da7ae0c0707beb2a9c/"
            "typing_extensions-4.15.0-py3-none-any.whl",
            "f0fa19c6845758ab08074a0cfa8b7aecb71c999ca73d62883bc25cc018c4e548",
            44614,
        });
        a.lock_hash = ComputeLockHash(a);
        return a;
    }
    return std::nullopt;
}

std::optional<RuntimeArtifact> PinnedRuntimeForCurrentPlatform() {
#if defined(_WIN32) && (defined(_M_X64) || defined(__x86_64__))
    return PinnedRuntimeForPlatform("win-amd64");
#elif defined(__linux__) && defined(__x86_64__)
    return PinnedRuntimeForPlatform("linux-amd64");
#else
    return std::nullopt;
#endif
}

fs::path RuntimeRoot(const fs::path& user_data) { return user_data / "runtime"; }

fs::path RuntimeFolder(const fs::path& user_data, std::string_view lock_hash) {
    return RuntimeRoot(user_data) / PathFromUtf8("python-" + std::string(lock_hash));
}

std::optional<fs::path> FindInstalledPython(const fs::path& user_data,
                                            const RuntimeArtifact& artifact) {
    if (user_data.empty() || artifact.lock_hash.empty() || artifact.python_rel.empty()) {
        return std::nullopt;
    }
    std::error_code ec;
    const fs::path dir = RuntimeFolder(user_data, artifact.lock_hash);
    if (!fs::is_regular_file(dir / PathFromUtf8(kReadyMarker), ec)) return std::nullopt;
    const fs::path py = dir / PathFromUtf8(artifact.python_rel);
    if (!fs::is_regular_file(py, ec)) return std::nullopt;
    return py;
}

size_t PruneOldRuntimes(const fs::path& user_data, std::string_view keep_lock_hash) {
    std::error_code ec;
    const fs::path root = RuntimeRoot(user_data);
    if (!fs::is_directory(root, ec)) return 0;

    const std::string keep_name = "python-" + std::string(keep_lock_hash);
    size_t removed = 0;
    for (const auto& entry : fs::directory_iterator(root, ec)) {
        if (!entry.is_directory(ec)) continue;
        const std::string name = PathToUtf8(entry.path().filename());
        if (!name.starts_with("python-") || name == keep_name) continue;
        std::error_code rm_ec;
        fs::remove_all(entry.path(), rm_ec);
        if (!rm_ec) removed++;
    }
    return removed;
}

std::optional<fs::path> FindScriptsParent(const fs::path& exe_dir) {
    if (exe_dir.empty()) return std::nullopt;
    std::error_code ec;

    // 1. Packaged layout: <band3>/content_import/__init__.py
    if (fs::is_regular_file(exe_dir / "content_import" / "__init__.py", ec)) {
        return exe_dir;
    }

    // 2. Developer / build-tree layout: walk up looking for tools/content_import/__init__.py
    fs::path cur = exe_dir;
    for (int depth = 0; depth < 6; ++depth) {
        const fs::path tools = cur / "tools";
        if (fs::is_regular_file(tools / "content_import" / "__init__.py", ec)) {
            return tools;
        }
        const fs::path parent = cur.parent_path();
        if (parent.empty() || parent == cur) break;
        cur = parent;
    }
    return std::nullopt;
}

std::string VerifyArchive(const fs::path& archive_path,
                          std::string_view expected_sha256,
                          uint64_t expected_size) {
    std::error_code ec;
    const uint64_t actual_size = fs::file_size(archive_path, ec);
    if (ec) return "Could not read downloaded runtime archive: " + ec.message();
    if (expected_size > 0 && actual_size != expected_size) {
        return "Downloaded runtime archive size mismatch (got " + std::to_string(actual_size) +
               ", expected " + std::to_string(expected_size) + ")";
    }

    std::ifstream in(archive_path, std::ios::binary);
    if (!in) return "Could not open downloaded runtime archive for verification";
    band3::net::Sha256 hasher;
    std::array<uint8_t, 65536> buf{};
    while (in) {
        in.read(reinterpret_cast<char*>(buf.data()), std::streamsize(buf.size()));
        const auto got = size_t(in.gcount());
        if (got > 0) hasher.Update({buf.data(), got});
    }
    if (!in.eof()) return "Error while hashing downloaded runtime archive";
    const std::string actual_sha = band3::net::Hex(hasher.Finish());
    if (actual_sha != LowerAscii(expected_sha256)) {
        return "Downloaded runtime archive failed SHA-256 verification";
    }
    return {};
}

std::error_code MoveIntoPlace(const fs::path& from, const fs::path& to, std::chrono::milliseconds patience) {
    constexpr std::chrono::milliseconds kWait{100};
    const auto until = std::chrono::steady_clock::now() + patience;
    std::error_code ec;
    for (;;) {
        fs::rename(from, to, ec);
        if (!ec || std::chrono::steady_clock::now() >= until) return ec;
        std::this_thread::sleep_for(kWait);
    }
}

std::string InstallRuntimeFromArchive(const fs::path& archive_path,
                                      const fs::path& user_data,
                                      const RuntimeArtifact& artifact,
                                      const std::vector<fs::path>& wheel_paths) {
    if (artifact.lock_hash.empty() || artifact.python_rel.empty()) {
        return "Invalid runtime artifact specification";
    }
    if (wheel_paths.size() != artifact.wheels.size()) {
        return "Missing wheel archives for runtime installation";
    }
    const std::string verify_err = VerifyArchive(archive_path, artifact.sha256, artifact.size);
    if (!verify_err.empty()) return verify_err;
    for (size_t i = 0; i < artifact.wheels.size(); ++i) {
        const auto& w = artifact.wheels[i];
        const std::string w_err = VerifyArchive(wheel_paths[i], w.sha256, w.size);
        if (!w_err.empty()) return w.name + ": " + w_err;
    }

    std::error_code ec;
    const fs::path final_dir = RuntimeFolder(user_data, artifact.lock_hash);
    const fs::path staging =
        RuntimeRoot(user_data) / PathFromUtf8("python-" + artifact.lock_hash + ".staging");
    fs::remove_all(staging, ec);
    fs::create_directories(staging, ec);
    if (ec) return "Could not create runtime staging folder: " + ec.message();

    std::string unpack_err;
    if (artifact.archive_kind == "zip") {
        unpack_err = ExtractZipToDir(archive_path, staging);
    } else if (artifact.archive_kind == "tar.gz") {
        unpack_err = ExtractTarGzToDir(archive_path, staging);
    } else {
        unpack_err = "Unsupported runtime archive format: " + artifact.archive_kind;
    }
    if (!unpack_err.empty()) {
        fs::remove_all(staging, ec);
        return unpack_err;
    }

    if (!wheel_paths.empty()) {
        const fs::path site_packages = staging / "site-packages";
        for (size_t i = 0; i < wheel_paths.size(); ++i) {
            const std::string w_unpack = ExtractZipToDir(wheel_paths[i], site_packages);
            if (!w_unpack.empty()) {
                fs::remove_all(staging, ec);
                return artifact.wheels[i].name + ": " + w_unpack;
            }
        }
    }

    const fs::path staged_py = staging / PathFromUtf8(artifact.python_rel);
    if (!fs::is_regular_file(staged_py, ec)) {
        fs::remove_all(staging, ec);
        return "Unpacked runtime is missing expected executable: " + artifact.python_rel;
    }

    {
        std::ofstream marker(staging / PathFromUtf8(kReadyMarker), std::ios::binary | std::ios::trunc);
        if (!marker) {
            fs::remove_all(staging, ec);
            return "Could not write runtime ready marker";
        }
        marker << artifact.lock_hash << "\n";
    }

    if (fs::exists(final_dir, ec)) {
        fs::remove_all(final_dir, ec);
        if (ec) {
            fs::remove_all(staging, ec);
            return "Could not replace previous runtime folder: " + ec.message();
        }
    }
    if (const std::error_code moved = MoveIntoPlace(staging, final_dir)) {
        fs::remove_all(staging, ec);
        return "Could not move unpacked runtime into place: " + moved.message();
    }

    PruneOldRuntimes(user_data, artifact.lock_hash);
    return {};
}

std::vector<std::string> BuildRunnerArgs(const fs::path& scripts_parent,
                                         const std::vector<std::string>& subcommand_args) {
    std::vector<std::string> out;
    out.reserve(4 + subcommand_args.size());
    out.push_back("-I");
    out.push_back("-c");
    out.emplace_back(kBootstrapCode);
    out.push_back(PathToUtf8(scripts_parent));
    out.insert(out.end(), subcommand_args.begin(), subcommand_args.end());
    return out;
}

fs::path ImportLogPath(const fs::path& user_data, std::string_view game, std::string_view stamp) {
    return user_data / "logs" /
           PathFromUtf8("import_" + std::string(game) + "_" + std::string(stamp) + ".log");
}

RunnerResult RunImportCommand(const RunnerCall& call) {
    RunnerResult out;
    out.log_path = call.log_path;

    std::ofstream log_file;
    if (!call.log_path.empty()) {
        std::error_code ec;
        fs::create_directories(call.log_path.parent_path(), ec);
        log_file.open(call.log_path, std::ios::binary | std::ios::trunc);
        if (log_file) {
            log_file << "# python: " << PathToUtf8(call.python_exe) << "\n";
            log_file << "# scripts: " << PathToUtf8(call.scripts_parent) << "\n";
            log_file << "# args:";
            for (const auto& a : call.args) log_file << " " << a;
            log_file << "\n";
            log_file.flush();
        }
    }

    const auto full_args = BuildRunnerArgs(call.scripts_parent, call.args);
    band3::video::ProcessOptions opts;
    opts.below_normal_priority = call.below_normal_priority;
    opts.end_with_parent = call.end_with_parent;

    const auto proc = band3::video::RunProcess(
        call.python_exe,
        full_args,
        [&](std::string_view line) {
            if (log_file) {
                log_file.write(line.data(), std::streamsize(line.size()));
                log_file.put('\n');
                log_file.flush();
            }
            if (const auto ev = ParseRunnerLine(line)) {
                out.last_event = *ev;
                if (ev->stage == "done") out.done_event = *ev;
                if (ev->stage == "identify") out.identify_event = *ev;
                if (ev->stage == "error" && !ev->error.empty()) out.error = ev->error;
                if (call.on_event) call.on_event(*ev);
            }
        },
        call.cancel,
        opts);

    out.started = proc.started;
    out.cancelled = proc.cancelled;
    out.exit_code = proc.exit_code;
    if (!proc.started) {
        out.error = "Could not start Python runtime: " + proc.error;
    } else if (proc.cancelled) {
        out.error = "Import cancelled";
    } else if (proc.exit_code != 0 && out.error.empty()) {
        out.error = "Importer exited with code " + std::to_string(proc.exit_code);
    }

    if (log_file) {
        log_file << "# exit_code: " << out.exit_code
                 << (out.cancelled ? " (cancelled)" : "") << "\n";
        log_file.flush();
    }
    return out;
}

}  // namespace band3::content_import
