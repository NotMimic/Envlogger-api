// LeakD Env Logger - by Prostone - leakd.fr
#define _CRT_SECURE_NO_WARNINGS
#include "fetch/fetch.h"

#include "core/identity.h"
#include "core/text.h"
#include "engine/env.h"
#include "exec/system/net.h"
#include "exec/system/outgoing.h"
#include "fetch/names.h"
#include "fetch/pretty.h"
#include "fetch/snippet.h"

#include <algorithm>
#include <charconv>
#include <cstdio>
#include <filesystem>
#include <optional>
#include <vector>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#else
#include <unistd.h>
#endif

namespace rbx::fetch {
namespace {

constexpr size_t kMaxInput = size_t(64) << 20;
constexpr double kDefaultTimeout = 60;

constexpr const char* kCodeHosts[] = {
    "raw.githubusercontent.com", "gist.githubusercontent.com", "github.com", "gist.github.com",
    "objects.githubusercontent.com", "release-assets.githubusercontent.com",
    "gitlab.com", "codeberg.org",
    "pastebin.com", "pastefy.app",
    "scriptblox.com", "rawscripts.net",
    "api.luarmor.net", "cdn.luarmor.net", "x.luarmor.net",
    "api.flowauth.net", "flowauth.net", "api.polsec.net",
};

std::filesystem::path toPath(const std::string& s) {
    return text::validUtf8(s) ? std::filesystem::path(std::u8string(s.begin(), s.end())) : std::filesystem::path(s);
}

// Discord: prostone_hel - leakd.fr
std::string fromPath(const std::filesystem::path& p) {
    std::u8string s = p.u8string();
    return std::string(s.begin(), s.end());
}

int refuse(const std::string& why) {
    std::fprintf(stderr, "error: %s\n", why.c_str());
    return 2;
}

bool readAll(std::FILE* file, std::string& out) {
    char chunk[1 << 16];
    size_t n;
    while (out.size() <= kMaxInput && (n = std::fread(chunk, 1, sizeof chunk, file)) > 0)
        out.append(chunk, n);
    return !std::ferror(file) && out.size() <= kMaxInput;
}

bool isTerminal(std::FILE* stream) {
#ifdef _WIN32
    return _isatty(_fileno(stream)) != 0;
#else
    return isatty(fileno(stream)) != 0;
#endif
}

bool looksLikeFile(std::string_view s) {
    return s.size() < 1024 && s.find_first_of("()\"'\n=;") == std::string_view::npos &&
           (s.ends_with(".lua") || s.ends_with(".luau") || s.ends_with(".txt") || s.find_first_of("/\\") != std::string_view::npos);
}

bool wholeNumber(const std::string& s, size_t& out, size_t lo, size_t hi) {
    auto [end, ec] = std::from_chars(s.data(), s.data() + s.size(), out);
    return !s.empty() && ec == std::errc() && end == s.data() + s.size() && out >= lo && out <= hi;
}

struct Arguments {
    std::string out;
    size_t files = Limits{}.maxFiles, megabytes = Limits{}.maxBytes >> 20;
    bool followAll = false, pretty = false, runAll = false, help = false;
    std::optional<std::string> input, key;
    std::vector<std::string> given;
    std::vector<std::string> posts;
    bool noKey = false;
    std::string log;
    std::vector<std::string> rest;
};

// by LeakD - leakd.fr
bool readPostHost(std::string host, std::vector<std::string>& hosts, std::string& error) {
    for (char& c : host)
        c = c >= 'A' && c <= 'Z' ? char(c - 'A' + 'a') : c;
    const std::optional<exec::system::net::Url> url = exec::system::net::parseUrl("https://" + host + "/");
    if (host.find_first_of("*/:?#@[]") != host.npos || host.find('.') == host.npos || !url || url->host != host) {
        error = "--allow-post: expected one whole host name, such as api.example.com, without https:// nor a port";
        return false;
    }
    if (exec::system::net::takesMessages(host)) {
        error = "--allow-post: " + host + " takes messages from scripts (webhooks). Nothing is posted there";
        return false;
    }
    if (std::find(hosts.begin(), hosts.end(), host) == hosts.end())
        hosts.push_back(host);
    if (hosts.size() > 10) {
        error = "--allow-post: at most 10 hosts";
        return false;
    }
    return true;
}

constexpr const char* kKeyNames[] = {"script_key", "key", "Key", "_G.script_key", "_G.key", "_G.Key"};

bool read(int argc, const char* const* argv, Arguments& a, std::string& error) {
    bool onlyInput = false;
    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        bool option = !onlyInput && arg.size() > 1 && arg[0] == '-' && arg.substr(0, arg.find('=')).find_first_of(" \t\r\n([") == std::string::npos;
        if (!option) {
            if (a.input) {
                error = "more than one script. A shell splits a script that holds quotes: put it in a file, or pipe it to rbxenv fetch";
                return false;
            }
            a.input = std::move(arg);
            continue;
        }
        if (arg == "--") {
            onlyInput = true;
            continue;
        }
        if (arg == "-h" || arg == "--help") {
            a.help = true;
            return true;
        }
        if (arg == "--follow-all") {
            a.followAll = true;
            continue;
        }
        if (arg == "--pretty") {
            a.pretty = true;
            continue;
        }
        if (arg == "--run-all") {
            a.runAll = true;
            continue;
        }
        if (arg == "--no-key") {
            a.noKey = true;
            continue;
        }
        size_t equals = arg.find('=');
        std::string name = arg.substr(0, equals);
        if (name == "--allow-post") {
            if (equals == std::string::npos && i + 1 >= argc) {
                error = "--allow-post: expected a host name";
                return false;
            }
            if (!readPostHost(equals != std::string::npos ? arg.substr(equals + 1) : std::string(argv[++i]), a.posts, error))
                return false;
            continue;
        }
        if (name == "--key" || name == "--arg") {
            if (equals == std::string::npos && i + 1 >= argc) {
                error = name + ": expected a text";
                return false;
            }
            std::string value = equals != std::string::npos ? arg.substr(equals + 1) : std::string(argv[++i]);
            if (value.size() > 4096 || (name == "--key" && value.empty()) || a.given.size() >= 20) {
                error = name + ": expected a text of at most 4096 bytes";
                return false;
            }
            if (name == "--key")
                a.key = std::move(value);
            else
                a.given.push_back(std::move(value));
            continue;
        }
        if (name == "--out" || name == "--max-files" || name == "--max-mb") {
            std::string value;
            if (equals != std::string::npos)
                value = arg.substr(equals + 1);
            else if (i + 1 < argc)
                value = argv[++i];
            bool ok = name == "--out"         ? !value.empty() && value.size() < 1024
                      : name == "--max-files" ? wholeNumber(value, a.files, 1, 5000)
                                              : wholeNumber(value, a.megabytes, 1, 2048);
            if (!ok) {
                error = name + (name == "--out" ? ": expected a folder" : ": expected a whole number, at least 1");
                return false;
            }
            if (name == "--out")
                a.out = value;
            continue;
        }
        if (name == "--script" || name == "--http-record" || name == "--http-replay") {
            error = name + " does not go with fetch";
            return false;
        }
        if (name == "--hookop" || name == "--reconstruct")
            a.log = name;
        int operands = optionOperands(name) - (equals != std::string::npos ? 1 : 0);
        a.rest.push_back(std::move(arg));
        for (; operands > 0 && i + 1 < argc; --operands)
            a.rest.push_back(argv[++i]);
    }
    return true;
}

// leakd.fr
int readInput(const Arguments& a, std::string& source, std::string& subject, std::string& shown, std::vector<Key>& keys) {
    std::string given;
    bool file = false;
    if (!a.input || *a.input == "-") {
        if (!a.input && isTerminal(stdin)) {
            std::fputs(usageText(), stderr);
            return 2;
        }
#ifdef _WIN32
        _setmode(_fileno(stdin), _O_BINARY);
#endif
        if (!readAll(stdin, given))
            return refuse("cannot read the standard input (at most 64 MB)");
        shown = "standard input";
    } else {
        std::error_code ec;
        file = a.input->size() < 1024 && a.input->find('\n') == std::string::npos && a.input->find('\0') == std::string::npos &&
               std::filesystem::is_regular_file(toPath(*a.input), ec);
        if (file) {
            std::FILE* f = text::openFile(*a.input, "rb");
            bool ok = f && readAll(f, given);
            if (f)
                std::fclose(f);
            if (!ok)
                return refuse("cannot read " + shownText(*a.input) + " (at most 64 MB)");
            shown = shownText(*a.input);
        } else if (!isUrl(trimmed(*a.input)) && a.input->find("](") == std::string::npos && looksLikeFile(*a.input)) {
            return refuse("no such file: " + shownText(*a.input));
        } else {
            given = *a.input;
        }
    }
    std::vector<std::string> notes;
    given = cleanPaste(std::move(given), notes);
    for (const std::string& note : notes)
        std::fprintf(stderr, "note: %s: taken out\n", note.c_str());
    std::string_view text = trimmed(given);
    if (text.empty())
        return refuse("nothing to run");
    if (isUrl(text)) {
        std::vector<std::string> arguments = a.given;
        if (arguments.empty() && a.key)
            arguments.push_back(*a.key);
        source = "loadstring(game:HttpGet(\"" + std::string(text) + "\"))(";
        for (size_t i = 0; i < arguments.size(); ++i)
            source += (i ? ", " : "") + fetch::quoted(arguments[i]);
        source += ")";
        shown = "an address";
    } else {
        if (!a.given.empty())
            return refuse("--arg goes with an address alone: this script calls the chunk itself, write the text there");
        source = std::move(given);
        if (!file && restoreQuotes(source))
            std::fputs("note: the quotes were lost on the way (PowerShell drops them) and were put back around the address and lone words. "
                       "If the script had others, put it in a file\n", stderr);
        if (shown.empty())
            shown = "script";
    }
    if (file)
        subject = cleanName(fromPath(toPath(*a.input).stem()), 50);
    keys = keysIn(source);
    if (std::vector<std::string> urls = urlsIn(source, 1); subject.empty() && !urls.empty())
        subject = subjectOfUrl(withoutKeys(urls.front(), keys));
    if (subject.empty())
        subject = "script";
    return -1;
}

// by Prostone
int makeFolder(const std::string& asked, const std::string& subject, std::string& folder) {
    std::error_code ec;
    std::filesystem::path path;
    if (!asked.empty()) {
        path = toPath(asked);
        std::filesystem::create_directories(path, ec);
        if (!std::filesystem::is_directory(path, ec))
            return refuse("cannot create the folder " + shownText(asked));
        if (!std::filesystem::is_empty(path, ec) || ec)
            return refuse(shownText(asked) + " already holds something: give --out a new folder");
    } else {
        for (int n = 1;; ++n) {
            path = toPath("fetch_" + subject + (n > 1 ? "-" + std::to_string(n) : ""));
            if (std::filesystem::create_directory(path, ec))
                break;
            if (ec || n >= 9999)
                return refuse("cannot create the folder " + fromPath(path) + ": give one with --out");
        }
    }
    path = std::filesystem::absolute(path, ec);
    folder = fromPath(path.lexically_normal());
    while (folder.size() > 3 && (folder.back() == '/' || folder.back() == '\\'))
        folder.pop_back();
    return -1;
}

Posting postingOf(const Arguments& a, const std::vector<Key>& keys) {
    Posting posting;
    posting.hosts = a.posts;
    if (a.posts.empty())
        return posting;
    std::string hosts;
    for (const std::string& host : a.posts)
        hosts += (hosts.empty() ? "" : ", ") + host;
    const bool any = std::any_of(keys.begin(), keys.end(), [](const Key& key) { return !isPlaceholder(key.value); });
    posting.needsKey = !any && !a.noKey;
    if (posting.needsKey)
        posting.notice = std::string(keys.empty() ? "no key was given" : "the key in the script is only an example") + ", so no POST will be sent to " + hosts +
                         ". Give yours with --key KEY or in the snippet, or --no-key when the link needs none";
    if (posting.needsKey)
        return posting;
    auto whose = [](const std::string& typed) { return typed.empty() ? " (made up for this installation, the same at every run)" : " (the one you gave)"; };
    std::string& text = posting.notice;
    text = "the POST requests of the script to " + hosts + " will really be sent. The server gets " + (any ? "your key, " : "") + "gethwid()" +
           whose(identity::typedHwid()) + " in the headers, and what the script puts in the body. ";
    for (const std::string& host : a.posts)
        if (host == "flowauth.net" || host.ends_with(".flowauth.net")) {
            text += "FlowAuth takes GetClientId()" + std::string(whose(identity::typedClientId())) + " for the hardware id of a key";
            text += !identity::typedHwid().empty() && identity::typedClientId().empty() ? ": --hwid does not change it, --client-id does. " : ". ";
            break;
        }
    text += "It can tie the key to these, use up an activation or a trial, or flag the key, and this cannot be taken back";
    return posting;
}

// made by Prostone - leakd.fr
}

int Session::prepare(int argc, const char* const* argv, Config& config, std::string& source) {
    Arguments a;
    std::string error, subject, shown;
    if (!read(argc, argv, a, error))
        return refuse(error);
    if (a.help) {
        std::fputs(usageText(), stdout);
        return 0;
    }
    config.timeoutSeconds = kDefaultTimeout;
    config.logToStdout = false;
    std::vector<const char*> rest{"rbxenv"};
    for (const std::string& arg : a.rest)
        rest.push_back(arg.c_str());
    bool help = false;
    if (!parseCommandLine(int(rest.size()), rest.data(), config, error, help))
        return refuse(error);
    if (!config.httpRecordDir.empty() || !config.httpReplayDir.empty())
        return refuse("recording and replaying HTTP do not go with fetch");
    if (!a.runAll && !a.log.empty())
        return refuse(a.log + " goes with --run-all");
    if (a.noKey && a.posts.empty())
        return refuse("--no-key goes with --allow-post");
    if (a.noKey && a.key)
        return refuse("--no-key and --key contradict each other");
    if (int code = readInput(a, source, subject, shown, keys_); code >= 0)
        return code;
    auto known = [&](const std::string& name) { return std::any_of(config.globals.begin(), config.globals.end(), [&](const auto& g) { return g.first == name; }); };
    for (const auto& [name, value] : config.globals)
        if (value.type == json::Value::Type::String && looksLikeKey(name, value.string))
            keys_.push_back({name, "global", value.string});
    if (a.key) {
        for (const char* name : kKeyNames)
            if (!known(name)) {
                json::Value value;
                value.type = json::Value::Type::String;
                value.string = *a.key;
                config.globals.emplace_back(name, std::move(value));
            }
        if (std::none_of(keys_.begin(), keys_.end(), [&](const Key& k) { return k.value == *a.key && k.given == "global"; }))
            keys_.insert(keys_.begin(), {"script_key", "global", *a.key});
    }

// LeakD Env Logger
    config.httpReadOnly = true;
    config.httpAnyPublic = a.followAll;
    config.httpPublic.assign(std::begin(kCodeHosts), std::end(kCodeHosts));
    for (const std::string& url : urlsIn(source, 200))
        if (std::optional<exec::system::net::Url> parsed = exec::system::net::parseUrl(url))
            config.httpPublic.push_back(parsed->host);
    config.httpPublic.insert(config.httpPublic.end(), a.posts.begin(), a.posts.end());
    Posting posting = postingOf(a, keys_);
    if (config.httpEverything) {
        posting.hosts = {"every host"};
        posting.needsKey = false;
        posting.notice = "everything the script sends really leaves, through the proxy: a server gets the key you gave, gethwid() and what the script puts in it. "
                         "It can tie a key to these, use up an activation or a trial, or flag the key, and this cannot be taken back";
    }
    if (!posting.needsKey)
        exec::system::net::postHosts() = a.posts;
    config.scriptPath = shown;

    limits_.maxFiles = a.files;
    limits_.maxBytes = a.megabytes << 20;
    pretty_ = a.pretty;
    whole_ = a.runAll;
    if (!a.runAll) {
        config.logReads = false;
        config.hookOps.clear();
        config.reconstructPath.clear();
    }
    if (int code = makeFolder(a.out, subject, folder_); code >= 0)
        return code;
    if (config.logPath.empty())
        config.logPath = folder_ + "/log.txt";
    log_ = config.logPath;
    if (!posting.notice.empty())
        std::fprintf(stderr, "note: %s\n", posting.notice.c_str());
    if (isTerminal(stderr))
        std::fprintf(stderr, "fetching, at most %g s (--timeout)...\n", config.timeoutSeconds);
    collector_ = std::make_shared<Collector>(folder_, limits_, keys_, std::move(posting), whole_);
    return -1;
}

void Session::hideKeys() {
    fetch::hideKeys(keys_);
}

void Session::attach(Env& env) {
    env.observer = collector_;
    env.deadline = env.started + std::chrono::milliseconds(static_cast<long long>(env.config.timeoutSeconds * 1000));
    collector_->attach(env);
}

// by LeakD
void Session::writePretty() {
    std::error_code ec;
    const std::string folder = folder_ + "/pretty";
    for (const File& file : collector_->files()) {
        if (!file.code || !file.compiled || file.name.empty() || file.name.starts_with("data/"))
            continue;
        std::string source;
        std::FILE* in = text::openFile(folder_ + "/" + file.name, "rb");
        bool ok = in && readAll(in, source);
        if (in)
            std::fclose(in);
        std::optional<std::string> copy = ok ? pretty(source) : std::nullopt;
        if (!copy)
            continue;
        std::filesystem::create_directory(toPath(folder), ec);
        if (std::FILE* out = text::openFile(folder + "/" + file.name, "wbx")) {
            std::fwrite(copy->data(), 1, copy->size(), out);
            std::fclose(out);
        }
    }
}

void Session::finish(const std::string& why) noexcept {
    try {
        if (!collector_)
            return;
        bool written = collector_->finish(why);
        hidden_ = collector_->hidden();
        if (written && pretty_)
            writePretty();
        std::fputs("\n", stdout);
        std::fputs(written ? collector_->report().c_str() : "The run could not be closed: index.json holds what was found until then\n", stdout);
        std::printf("\n%s\n", folder_.c_str());
        std::fflush(stdout);
        collector_.reset();
    } catch (const std::exception&) {
    }
}

void Session::cleanLog() noexcept {
    try {
        if (!hidden_.cleanFile(log_))
            std::fputs("warning: log.txt could not be cleaned: it may show a token of the loader\n", stderr);
    } catch (const std::exception&) {
        std::fputs("warning: log.txt could not be cleaned: it may show a token of the loader\n", stderr);
    }
}

// Discord: prostone_hel - leakd.fr
const char* usageText() {
    return R"(rbxenv fetch - run a loadstring as an executor would and keep every file it loads

usage: rbxenv fetch [options] 'loadstring(game:HttpGet("https://..."))()'
       rbxenv fetch [options] https://...          the same, from the address alone
       rbxenv fetch [options] script.lua
       ... | rbxenv fetch                          from the standard input

The script runs unmodified in the environment, until it has nothing more to load. What it
downloads, decodes, loads and runs is written byte for byte to one folder, in order of
execution, with index.txt and index.json (address, who loaded it and at which line, size,
SHA-256, status, errors) and log.txt (requests, loads, errors, kicks, the end). What was
downloaded and never run is in its "data" folder. Nothing is opened or run outside the
environment.

Behind a loader, "Main script:" names the file the loader ends up running ("main" in
index.json). When a server refuses, its answer is shown instead: "failed: ADDRESS, 403",
"the player was kicked by 002: REASON".

  --out DIR                new or empty folder for the result
                           (default: fetch_NAME in the current directory)
  --pretty                 also write reindented copies to the "pretty" folder
  --max-files N            files kept, and as many that were not run (500)
  --max-mb N               size of all files, and of all downloads (200); one is 16 MB at most
  --timeout SECONDS        real time for the whole run (60)
  --run-all                run the script to its end and log all it does, as rbxenv does

keys: a snippet is run as it was pasted, with the key it holds
  --key KEY                with an address alone: the key, given to the script where scripts look for
                           it (script_key, Key, _G.Key...) and to the chunk, (...)("KEY")
  --arg VALUE              with an address alone: another argument of the chunk; repeatable
  --global NAME=VALUE      any other name

network
  Only the hosts named in what you give and public code hosts are contacted: GitHub,
  GitLab, Codeberg, Pastebin, Pastefy, ScriptBlox, Luarmor, FlowAuth, PolSec. They see
  the IP address of this computer. Only GET and HEAD leave; anything else a script sends stays here.
  --allow-host HOST        contact this host too; repeatable
  --follow-all             contact any public host
  --allow-post HOST        for this run, let the script send its POST requests to this host, over
                           https; repeatable. For a service that checks a key of yours that way:
                           its server can tie the key to the hardware id of this installation, use
                           up an activation or a trial, or flag the key. Without a key nothing is
                           posted. Not for webhooks; WebSockets never leave
  --no-key                 with --allow-post: the link needs no key
  --allow-all --proxy URL  let everything leave, to any public host and through that proxy: POST,
                           webhooks and WebSockets too (see rbxenv --help)
  --hwid TEXT              what gethwid() and the headers of every request give, when your key is tied to
                           your own. Else it is made up once for this installation and stays the same
  --client-id GUID         the same for GetClientId(), which some services take for the hardware id
                           (FlowAuth). index.json says which of the two each POST held
  Local and private addresses are refused unless given to --allow-host.

The other options of rbxenv apply too (rbxenv --help). A hub often picks a script by game:
--place-id N gives the one of that game.

Log.txt, the index, the file names and the copy of what you gave show <script_key> for a key
and *** for the tokens in the addresses. The other files are kept as received: a server can
write your key in the code it sends (the summary says so when it does), so read a folder
before you share it. Some services answer nothing before a POST: "Main script: not reached"
then says which, and index.json keeps what it would have sent (notSent). With --allow-post it
keeps each POST and its answer (posted). The identifiers show as <hwid> and <client id>.

Exit code: 0 done, 1 the script raised an error or was stopped, 2 bad arguments, 3 the
environment failed. The folder is there in all cases but 2.
)";
}

// by LeakD - leakd.fr
}
