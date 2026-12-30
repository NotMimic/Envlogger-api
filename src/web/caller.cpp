// LeakD Env Logger - by Prostone - leakd.fr
#include "web/caller.h"

#include <string>
#include <vector>

#include <winsock2.h>
#include <windows.h>
#include <iphlpapi.h>

namespace web {

Caller callerOf(int from, int port, const std::filesystem::path& engine) {
    std::vector<DWORD> table(4096);
    DWORD size = 0, error = ERROR_INSUFFICIENT_BUFFER;
    for (int attempt = 0; error == ERROR_INSUFFICIENT_BUFFER && attempt < 5; ++attempt) {
        if (size > table.size() * sizeof(DWORD)) table.resize(size / sizeof(DWORD) + 1024);
        size = DWORD(table.size() * sizeof(DWORD));
        error = GetExtendedTcpTable(table.data(), &size, FALSE, AF_INET, TCP_TABLE_OWNER_PID_CONNECTIONS, 0);
    }
    if (error != NO_ERROR) return Caller::Gone;
    const auto* rows = reinterpret_cast<const MIB_TCPTABLE_OWNER_PID*>(table.data());
    DWORD process = 0;
    for (DWORD i = 0; i < rows->dwNumEntries && !process; ++i)
        if (ntohs(u_short(rows->table[i].dwLocalPort)) == from && ntohs(u_short(rows->table[i].dwRemotePort)) == port &&
            rows->table[i].dwRemoteAddr == htonl(INADDR_LOOPBACK))
            process = rows->table[i].dwOwningPid;
    if (!process) return Caller::Gone;
    HANDLE handle = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, process);
    if (!handle) return GetLastError() == ERROR_ACCESS_DENIED ? Caller::Other : Caller::Gone;
    std::wstring name(32768, L'\0');
    DWORD length = DWORD(name.size());
    const bool known = QueryFullProcessImageNameW(handle, 0, name.data(), &length);
    CloseHandle(handle);
    if (!known) return Caller::Gone;
    const std::wstring file = std::filesystem::path(name.substr(0, length)).filename().wstring();
    return _wcsicmp(file.c_str(), L"rbxenv.exe") == 0 || _wcsicmp(file.c_str(), engine.filename().c_str()) == 0 ? Caller::Engine : Caller::Other;
}

namespace {
thread_local Caller tCaller = Caller::Gone;
}

void newConnection() { tCaller = Caller::Gone; }

Caller callerOnce(int from, int port, const std::filesystem::path& engine) {
    if (tCaller == Caller::Gone) tCaller = callerOf(from, port, engine);
    return tCaller;
}

// by LeakD - leakd.fr
}
