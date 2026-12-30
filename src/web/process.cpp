// LeakD Env Logger - by Prostone - leakd.fr
#include "web/process.h"

#include "web/util.h"
#include "web/walls.h"

#include <algorithm>
#include <chrono>
#include <thread>

#include <windows.h>

namespace web {
namespace {

constexpr size_t kMaxErrorOutput = 8 << 10;

struct Handle {
    HANDLE h = nullptr;
    Handle() = default;
    explicit Handle(HANDLE handle) : h(handle == INVALID_HANDLE_VALUE ? nullptr : handle) {}
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    ~Handle() { close(); }
    void close() {
        if (h) CloseHandle(h);
        h = nullptr;
    }
    void reset(HANDLE handle) {
        close();
        h = handle == INVALID_HANDLE_VALUE ? nullptr : handle;
    }
    explicit operator bool() const { return h != nullptr; }
};

std::string systemError(const char* what) {
    return std::string(what) + " failed (Windows error " + std::to_string(GetLastError()) + ")";
}

std::wstring environmentBlock(const std::filesystem::path& temp, const std::vector<std::pair<std::string, std::string>>& more) {
    std::wstring block;
    auto add = [&](const wchar_t* name, const std::wstring& value) {
        block += name;
        block += L'=';
        block += value;
        block += L'\0';
    };
    auto copy = [&](const wchar_t* name) {
        if (std::any_of(more.begin(), more.end(), [&](const auto& given) { return widen(given.first) == name; })) return;
        DWORD size = GetEnvironmentVariableW(name, nullptr, 0);
        if (!size) return;
        std::wstring value(size, L'\0');
        value.resize(GetEnvironmentVariableW(name, value.data(), size));
        add(name, value);
    };
    copy(L"ASAN_OPTIONS");
    copy(L"LOCALAPPDATA");
#if defined(__SANITIZE_ADDRESS__) || !defined(NDEBUG)
    copy(L"PATH");
#endif
    for (const auto& [name, value] : more) add(widen(name).c_str(), widen(value));
    copy(L"RBXENV_SETTINGS");
    copy(L"SystemDrive");
    copy(L"SystemRoot");
    add(L"TEMP", temp.wstring());
    add(L"TMP", temp.wstring());
    copy(L"windir");
    block += L'\0';
    return block;
}

// Discord: prostone_hel - leakd.fr
}

void appendArgument(std::wstring& commandLine, std::wstring_view argument) {
    if (!commandLine.empty()) commandLine += L' ';
    if (!argument.empty() && argument.find_first_of(L" \t\n\v\"") == std::wstring_view::npos) {
        commandLine += argument;
        return;
    }
    commandLine += L'"';
    for (size_t i = 0;; ++i) {
        size_t backslashes = 0;
        while (i < argument.size() && argument[i] == L'\\') {
            ++i;
            ++backslashes;
        }
        if (i == argument.size()) {
            commandLine.append(backslashes * 2, L'\\');
            break;
        }
        if (argument[i] == L'"') commandLine.append(backslashes * 2 + 1, L'\\');
        else commandLine.append(backslashes, L'\\');
        commandLine += argument[i];
    }
    commandLine += L'"';
}

ProcessOutcome runProcess(const std::filesystem::path& exe, const std::vector<std::string>& args,
    const std::filesystem::path& directory, const ProcessLimits& limits, const std::atomic<bool>& cancel) {
    ProcessOutcome outcome;

    Handle job(CreateJobObjectW(nullptr, nullptr));
    Handle port(CreateIoCompletionPort(INVALID_HANDLE_VALUE, nullptr, 0, 1));
    if (!job || !port) {
        outcome.error = systemError("CreateJobObject");
        return outcome;
    }
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION info{};
    info.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE | JOB_OBJECT_LIMIT_PROCESS_MEMORY |
                                            JOB_OBJECT_LIMIT_JOB_MEMORY | JOB_OBJECT_LIMIT_ACTIVE_PROCESS |
                                            JOB_OBJECT_LIMIT_DIE_ON_UNHANDLED_EXCEPTION | JOB_OBJECT_LIMIT_PRIORITY_CLASS;
    info.BasicLimitInformation.PriorityClass = BELOW_NORMAL_PRIORITY_CLASS;
    info.BasicLimitInformation.ActiveProcessLimit = 1;
    info.ProcessMemoryLimit = limits.memoryBytes;
    info.JobMemoryLimit = limits.memoryBytes;
    JOBOBJECT_BASIC_UI_RESTRICTIONS ui{};
    ui.UIRestrictionsClass = JOB_OBJECT_UILIMIT_HANDLES | JOB_OBJECT_UILIMIT_READCLIPBOARD |
                             JOB_OBJECT_UILIMIT_WRITECLIPBOARD | JOB_OBJECT_UILIMIT_SYSTEMPARAMETERS |
                             JOB_OBJECT_UILIMIT_DISPLAYSETTINGS | JOB_OBJECT_UILIMIT_GLOBALATOMS |
                             JOB_OBJECT_UILIMIT_DESKTOP | JOB_OBJECT_UILIMIT_EXITWINDOWS;
    JOBOBJECT_ASSOCIATE_COMPLETION_PORT association{job.h, port.h};
    if (!SetInformationJobObject(job.h, JobObjectExtendedLimitInformation, &info, sizeof info) ||
        !SetInformationJobObject(job.h, JobObjectBasicUIRestrictions, &ui, sizeof ui) ||
        !SetInformationJobObject(job.h, JobObjectAssociateCompletionPortInformation, &association, sizeof association)) {
        outcome.error = systemError("SetInformationJobObject");
        return outcome;
    }

// by LeakD - leakd.fr
    SECURITY_ATTRIBUTES inherit{sizeof inherit, nullptr, TRUE};
    Handle nul(CreateFileW(L"NUL", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &inherit,
        OPEN_EXISTING, 0, nullptr));
    HANDLE readEnd = nullptr, writeEnd = nullptr;
    if (!nul || !CreatePipe(&readEnd, &writeEnd, &inherit, 0)) {
        outcome.error = systemError("CreatePipe");
        return outcome;
    }
    Handle errorRead(readEnd), errorWrite(writeEnd);
    SetHandleInformation(errorRead.h, HANDLE_FLAG_INHERIT, 0);

    HANDLE inherited[] = {nul.h, errorWrite.h};
    DWORD64 policies = mitigations();
    DWORD noChildren = PROCESS_CREATION_CHILD_PROCESS_RESTRICTED;
    SIZE_T attributeSize = 0;
    InitializeProcThreadAttributeList(nullptr, 3, 0, &attributeSize);
    std::vector<char> attributeStorage(attributeSize);
    auto attributes = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attributeStorage.data());
    if (!InitializeProcThreadAttributeList(attributes, 3, 0, &attributeSize)) {
        outcome.error = systemError("InitializeProcThreadAttributeList");
        return outcome;
    }
    bool listed = UpdateProcThreadAttribute(
        attributes, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, inherited, sizeof inherited, nullptr, nullptr);
    UpdateProcThreadAttribute(attributes, 0, PROC_THREAD_ATTRIBUTE_MITIGATION_POLICY, &policies, sizeof policies, nullptr, nullptr);
    UpdateProcThreadAttribute(attributes, 0, PROC_THREAD_ATTRIBUTE_CHILD_PROCESS_POLICY, &noChildren, sizeof noChildren, nullptr, nullptr);

    STARTUPINFOEXW startup{};
    startup.StartupInfo.cb = sizeof startup;
    startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    startup.StartupInfo.hStdInput = nul.h;
    startup.StartupInfo.hStdOutput = nul.h;
    startup.StartupInfo.hStdError = errorWrite.h;
    startup.lpAttributeList = attributes;

    std::wstring commandLine;
    appendArgument(commandLine, exe.wstring());
    for (const std::string& arg : args) appendArgument(commandLine, widen(arg));
    std::wstring environment = environmentBlock(directory, limits.environment);

    PROCESS_INFORMATION process{};
    bool created = false;
    for (Wall wall = limits.network ? Wall::Low : Wall::Container; listed && !created; wall = wall == Wall::Container ? Wall::Low : Wall::None) {
        WalledToken token(wall, directory);
        if (wall != Wall::None && !token.get()) {
            outcome.wallProblem = token.problem();
            continue;
        }
        std::wstring line = commandLine;
        constexpr DWORD how = CREATE_SUSPENDED | DETACHED_PROCESS | EXTENDED_STARTUPINFO_PRESENT | CREATE_UNICODE_ENVIRONMENT;
        created = token.get() ? CreateProcessAsUserW(token.get(), exe.c_str(), line.data(), nullptr, nullptr, TRUE, how, environment.data(),
                                    directory.c_str(), &startup.StartupInfo, &process)
                              : CreateProcessW(exe.c_str(), line.data(), nullptr, nullptr, TRUE, how, environment.data(), directory.c_str(),
                                    &startup.StartupInfo, &process);
        outcome.wall = wallName(wall);
        if (created || wall == Wall::None) break;
        outcome.wallProblem = "Windows error " + std::to_string(GetLastError());
    }
    std::string createError = created ? std::string() : systemError("CreateProcess");
    DeleteProcThreadAttributeList(attributes);
    errorWrite.close();
    if (!created) {
        outcome.error = createError;
        return outcome;
    }
    Handle processHandle(process.hProcess), threadHandle(process.hThread);
    if (!AssignProcessToJobObject(job.h, processHandle.h)) {
        outcome.error = systemError("AssignProcessToJobObject");
        TerminateProcess(processHandle.h, 1);
        WaitForSingleObject(processHandle.h, 5000);
        return outcome;
    }

// leakd.fr
    std::string errorOutput;
    std::thread reader([&] {
        char buffer[4096];
        DWORD n = 0;
        while (ReadFile(errorRead.h, buffer, sizeof buffer, &n, nullptr) && n)
            if (errorOutput.size() < kMaxErrorOutput)
                errorOutput.append(buffer, std::min<size_t>(n, kMaxErrorOutput - errorOutput.size()));
    });

    auto started = std::chrono::steady_clock::now();
    auto deadline = started + std::chrono::duration_cast<std::chrono::steady_clock::duration>(
                                  std::chrono::duration<double>(limits.hardTimeoutSeconds));
    outcome.started = true;
    ResumeThread(threadHandle.h);
    while (WaitForSingleObject(processHandle.h, 30) == WAIT_TIMEOUT) {
        if (cancel) outcome.cancelled = true;
        else if (std::chrono::steady_clock::now() > deadline) outcome.timedOut = true;
        else continue;
        TerminateJobObject(job.h, 1);
        WaitForSingleObject(processHandle.h, 10'000);
        break;
    }
    outcome.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
    GetExitCodeProcess(processHandle.h, &outcome.exitCode);
    TerminateJobObject(job.h, 1);
    reader.join();
    outcome.errorOutput = std::move(errorOutput);

    DWORD message = 0;
    ULONG_PTR key = 0;
    LPOVERLAPPED overlapped = nullptr;
    while (GetQueuedCompletionStatus(port.h, &message, &key, &overlapped, 50) && message != JOB_OBJECT_MSG_ACTIVE_PROCESS_ZERO)
        if (message == JOB_OBJECT_MSG_PROCESS_MEMORY_LIMIT || message == JOB_OBJECT_MSG_JOB_MEMORY_LIMIT)
            outcome.memoryLimit = true;
    return outcome;
}

}
