// LeakD Env Logger - by Prostone - leakd.fr
#include "web/keeper.h"

#include "web/process.h"
#include "web/versions.h"

#include <algorithm>
#include <cstdio>
#include <cwchar>

#include <windows.h>
#include <shellapi.h>

namespace web {

std::wstring WorkerPlan::text() const {
    return std::to_wstring(socket) + L',' + std::to_wstring(ready) + L',' + std::to_wstring(refused);
}

std::optional<WorkerPlan> WorkerPlan::parse(const std::wstring& text) {
    WorkerPlan plan;
    unsigned long long socket = 0, ready = 0;
    if (std::swscanf(text.c_str(), L"%llu,%llu,%d", &socket, &ready, &plan.refused) != 3) return std::nullopt;
    plan.socket = uintptr_t(socket);
    plan.ready = uintptr_t(ready);
    return plan;
}

namespace {

struct Started {
    HANDLE process = nullptr, ready = nullptr;
};

bool start(const KeeperTask& task, int build, int refused, HANDLE job, Started& out) {
    SECURITY_ATTRIBUTES inherit{sizeof inherit, nullptr, TRUE};
    out.ready = CreateEventW(&inherit, TRUE, FALSE, nullptr);
    WorkerPlan plan{task.socket, uintptr_t(out.ready), refused};
    std::wstring command;
    const std::filesystem::path program = versionFolder(task.dist, build) / "rbxenv-web.exe";
    appendArgument(command, program.wstring());
    for (const std::wstring& argument : task.arguments) appendArgument(command, argument);
    appendArgument(command, L"--worker");
    appendArgument(command, plan.text());

    STARTUPINFOEXW startup{};
    startup.StartupInfo.cb = sizeof startup;
    HANDLE inherited[5] = {HANDLE(task.socket), out.ready};
    DWORD count = 2;
    HANDLE streams[] = {GetStdHandle(STD_INPUT_HANDLE), GetStdHandle(STD_OUTPUT_HANDLE), GetStdHandle(STD_ERROR_HANDLE)};
    auto usable = [](HANDLE stream) { return stream && stream != INVALID_HANDLE_VALUE; };
    bool redirected = false;
    for (HANDLE stream : streams) {
        DWORD mode = 0;
        redirected = redirected || (usable(stream) && !GetConsoleMode(stream, &mode));
    }
    if (redirected) {
        for (HANDLE stream : streams)
            if (usable(stream) && std::find(inherited, inherited + count, stream) == inherited + count &&
                SetHandleInformation(stream, HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT))
                inherited[count++] = stream;
        startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
        startup.StartupInfo.hStdInput = streams[0];
        startup.StartupInfo.hStdOutput = streams[1];
        startup.StartupInfo.hStdError = streams[2];
    }
    SIZE_T size = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
    std::vector<char> storage(size);
    startup.lpAttributeList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(storage.data());
    SetHandleInformation(HANDLE(task.socket), HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT);
    PROCESS_INFORMATION process{};
    bool ok = InitializeProcThreadAttributeList(startup.lpAttributeList, 1, 0, &size) &&
              UpdateProcThreadAttribute(startup.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, inherited,
                  count * sizeof(HANDLE), nullptr, nullptr) &&
              CreateProcessW(program.c_str(), command.data(), nullptr, nullptr, TRUE,
                  CREATE_SUSPENDED | EXTENDED_STARTUPINFO_PRESENT, nullptr, nullptr, &startup.StartupInfo, &process);
    DeleteProcThreadAttributeList(startup.lpAttributeList);
    if (!ok) {
        CloseHandle(out.ready);
        out.ready = nullptr;
        return false;
    }
    AssignProcessToJobObject(job, process.hProcess);
    ResumeThread(process.hThread);
    CloseHandle(process.hThread);
    out.process = process.hProcess;
    return true;
}

// by LeakD - leakd.fr
}

int keepServer(const KeeperTask& task, const std::atomic<bool>& stopping) {
    HANDLE job = CreateJobObjectW(nullptr, nullptr);
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof limits);

    int good = 0;
    int refused = 0;
    int failures = 0;
    bool opened = false;
    DWORD code = 1;
    for (;;) {
        int build = currentBuild(task.dist);
        if (!build || build == refused) build = good ? good : task.build;
        Started server;
        bool answered = false;
        if (start(task, build, refused, job, server)) {
            HANDLE either[] = {server.ready, server.process};
            answered = WaitForMultipleObjects(2, either, FALSE, INFINITE) == WAIT_OBJECT_0;
            if (answered) {
                good = build;
                failures = 0;
                if (!opened && !task.openUrl.empty())
                    ShellExecuteW(nullptr, L"open", task.openUrl.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
                opened = true;
            }
            WaitForSingleObject(server.process, INFINITE);
            GetExitCodeProcess(server.process, &code);
            CloseHandle(server.process);
            CloseHandle(server.ready);
        }
        if (stopping) break;
        if (answered && code == kHandOver) continue;
        if (answered || ++failures > 2) break;
        std::printf("the server program of build %d did not start, going on with an earlier one\n", build);
        std::fflush(stdout);
        refused = build;
    }
    CloseHandle(job);
    return int(code);
}

}

// leakd.fr
