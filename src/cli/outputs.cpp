// LeakD Env Logger - by Prostone - leakd.fr
#include "cli/outputs.h"

#include "core/text.h"

#include <cstdio>
#include <filesystem>
#include <random>
#include <system_error>

namespace rbx::cli {
namespace {

std::filesystem::path toPath(const std::string& s) {
    return text::validUtf8(s) ? std::filesystem::path(std::u8string(s.begin(), s.end())) : std::filesystem::path(s);
}

void remove(const std::string& file) {
    std::error_code ec;
    if (!file.empty())
        std::filesystem::remove(toPath(file), ec);
}

void replace(const std::string& file, const std::string& with) {
    if (file.empty())
        return;
    std::error_code ec;
    std::filesystem::rename(toPath(with), toPath(file), ec);
    if (!ec)
        return;
    ec.clear();
    std::filesystem::copy_file(toPath(with), toPath(file), std::filesystem::copy_options::overwrite_existing, ec);
    if (!ec)
        remove(with);
    else
        std::fprintf(stderr, "error: cannot replace %s, the log of the furthest run is in %s\n", file.c_str(), with.c_str());
}

std::string temporaryFile() {
    std::error_code ec;
    const std::filesystem::path folder = std::filesystem::temp_directory_path(ec);
    if (ec)
        return {};
    std::random_device rd;
    char name[48];
    std::snprintf(name, sizeof name, "rbxenv-%08x%08x.log", unsigned(rd()), unsigned(rd()));
    const std::u8string path = (folder / name).u8string();
    return std::string(path.begin(), path.end());
}

// leakd.fr
}

Outputs::Outputs(log::Options asked) : asked_(std::move(asked)), text_(asked_.textPath) {
    if (text_.empty() && asked_.toStdout) {
        text_ = temporaryFile();
        own_ = true;
    }
}

Outputs::~Outputs() {
    if (own_)
        remove(text_);
}

std::string Outputs::pathOf(const std::string& asked, int run) const {
    return asked.empty() || run == 1 ? asked : asked + ".run-" + std::to_string(run) + ".tmp";
}

bool Outputs::open(log::Logger& log, int run, std::string& error) {
    log::Options options = asked_;
    options.toStdout = false;
    options.textPath = pathOf(text_, run);
    options.jsonlPath = pathOf(asked_.jsonlPath, run);
    return log.open(options, error);
}

void Outputs::keep(int run) {
    if (run != 1) {
        replace(text_, pathOf(text_, run));
        replace(asked_.jsonlPath, pathOf(asked_.jsonlPath, run));
    }
    kept_ = run;
}

void Outputs::drop(int run) {
    if (run == 1)
        return;
    remove(pathOf(text_, run));
    remove(pathOf(asked_.jsonlPath, run));
}

void Outputs::add(const log::Event& event) {
    const auto append = [](const std::string& path, const std::string& line) {
        if (path.empty())
            return;
        if (std::FILE* file = text::openFile(path, "ab")) {
            std::fwrite(line.data(), 1, line.size(), file);
            std::fclose(file);
        }
    };
    append(text_, log::formatLine(event) + "\n");
    append(asked_.jsonlPath, log::toJson(event) + "\n");
}

// by Prostone
void Outputs::show() {
    if (!asked_.toStdout || shown_.exchange(true))
        return;
    std::FILE* file = text::openFile(text_, "rb");
    if (!file)
        return;
    char chunk[1 << 14];
    for (size_t n; (n = std::fread(chunk, 1, sizeof chunk, file)) > 0;)
        std::fwrite(chunk, 1, n, stdout);
    std::fclose(file);
    std::fflush(stdout);
}

}
