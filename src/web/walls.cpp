// LeakD Env Logger - by Prostone - leakd.fr
#include "web/walls.h"

#include <random>

#include <aclapi.h>
#include <sddl.h>
#include <winternl.h>

#pragma comment(lib, "advapi32")
#pragma comment(lib, "ntdll")

namespace web {
namespace {

struct Local {
    void* p = nullptr;
    ~Local() {
        if (p) LocalFree(p);
    }
};

struct Sid {
    PSID p = nullptr;
    ~Sid() {
        if (p) FreeSid(p);
    }
};

struct Token {
    HANDLE h = nullptr;
    ~Token() {
        if (h) CloseHandle(h);
    }
};

using CreateLowBox = NTSTATUS(NTAPI*)(PHANDLE token, HANDLE from, ACCESS_MASK access, POBJECT_ATTRIBUTES attributes, PSID package,
    ULONG capabilityCount, PSID_AND_ATTRIBUTES capabilities, ULONG handleCount, HANDLE* handles);

bool plainToken(HANDLE& out) {
    Token own;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_DUPLICATE | TOKEN_ASSIGN_PRIMARY | TOKEN_QUERY | TOKEN_ADJUST_DEFAULT, &own.h)) return false;
    SID_IDENTIFIER_AUTHORITY nt = SECURITY_NT_AUTHORITY;
    Sid administrators;
    if (!AllocateAndInitializeSid(&nt, 2, SECURITY_BUILTIN_DOMAIN_RID, DOMAIN_ALIAS_RID_ADMINS, 0, 0, 0, 0, 0, 0, &administrators.p)) return false;
    SID_AND_ATTRIBUTES denied{administrators.p, 0};
    return CreateRestrictedToken(own.h, DISABLE_MAX_PRIVILEGE, 1, &denied, 0, nullptr, 0, nullptr, &out);
}

// made by Prostone - leakd.fr
bool lowerIntegrity(HANDLE token) {
    SID_IDENTIFIER_AUTHORITY label = SECURITY_MANDATORY_LABEL_AUTHORITY;
    Sid low;
    if (!AllocateAndInitializeSid(&label, 1, SECURITY_MANDATORY_LOW_RID, 0, 0, 0, 0, 0, 0, 0, &low.p)) return false;
    TOKEN_MANDATORY_LABEL level{{low.p, SE_GROUP_INTEGRITY}};
    return SetTokenInformation(token, TokenIntegrityLevel, &level, sizeof level + GetLengthSid(low.p));
}

bool allow(const std::filesystem::path& folder, PSID who) {
    PACL before = nullptr;
    Local descriptor, after;
    std::wstring name = folder.wstring();
    DWORD error = GetNamedSecurityInfoW(name.data(), SE_FILE_OBJECT, DACL_SECURITY_INFORMATION, nullptr, nullptr, &before, nullptr, &descriptor.p);
    EXPLICIT_ACCESSW rule{};
    rule.grfAccessPermissions = FILE_GENERIC_READ | FILE_GENERIC_WRITE | DELETE;
    rule.grfAccessMode = GRANT_ACCESS;
    rule.grfInheritance = SUB_CONTAINERS_AND_OBJECTS_INHERIT;
    rule.Trustee.TrusteeForm = TRUSTEE_IS_SID;
    rule.Trustee.ptstrName = static_cast<LPWSTR>(who);
    if (!error) error = SetEntriesInAclW(1, &rule, before, reinterpret_cast<PACL*>(&after.p));
    if (!error) error = SetNamedSecurityInfoW(name.data(), SE_FILE_OBJECT, DACL_SECURITY_INFORMATION, nullptr, nullptr, static_cast<PACL>(after.p), nullptr);
    SetLastError(error);
    return !error;
}

}

const char* wallName(Wall wall) { return wall == Wall::Container ? "container" : wall == Wall::Low ? "low" : "none"; }

bool openToLow(const std::filesystem::path& folder) {
    std::error_code ec;
    std::filesystem::create_directories(folder, ec);
    Local descriptor;
    PACL label = nullptr;
    BOOL there = FALSE, byDefault = FALSE;
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(L"S:(ML;OICI;NW;;;LW)", SDDL_REVISION_1, &descriptor.p, nullptr) ||
        !GetSecurityDescriptorSacl(descriptor.p, &there, &label, &byDefault) || !there)
        return false;
    std::wstring name = folder.wstring();
    const DWORD error = SetNamedSecurityInfoW(name.data(), SE_FILE_OBJECT, LABEL_SECURITY_INFORMATION, nullptr, nullptr, nullptr, label);
    SetLastError(error);
    return !error;
}

WalledToken::WalledToken(Wall wall, const std::filesystem::path& directory) {
    if (wall == Wall::None || make(wall, directory)) return;
    problem_ = "Windows error " + std::to_string(GetLastError());
    if (token_) CloseHandle(token_);
    token_ = nullptr;
}

// LeakD Env Logger
WalledToken::~WalledToken() {
    if (token_) CloseHandle(token_);
}

bool WalledToken::make(Wall wall, const std::filesystem::path& directory) {
    if (wall == Wall::Low) return plainToken(token_) && lowerIntegrity(token_) && openToLow(directory);
    static const auto create = reinterpret_cast<CreateLowBox>(reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtCreateLowBoxToken")));
    Token plain;
    if (!create || !plainToken(plain.h)) return false;
    SID_IDENTIFIER_AUTHORITY packages = SECURITY_APP_PACKAGE_AUTHORITY;
    std::random_device random;
    Sid own;
    if (!AllocateAndInitializeSid(&packages, SECURITY_APP_PACKAGE_RID_COUNT, SECURITY_APP_PACKAGE_BASE_RID, random(), random(), random(), random(),
            random(), random(), random(), &own.p))
        return false;
    OBJECT_ATTRIBUTES attributes{};
    attributes.Length = sizeof attributes;
    if (const NTSTATUS status = create(&token_, plain.h, MAXIMUM_ALLOWED, &attributes, own.p, 0, nullptr, 0, nullptr); status < 0) {
        token_ = nullptr;
        SetLastError(RtlNtStatusToDosError(status));
        return false;
    }
    return allow(directory, own.p);
}

DWORD64 mitigations() {
    DWORD64 all = PROCESS_CREATION_MITIGATION_POLICY_DEP_ENABLE | PROCESS_CREATION_MITIGATION_POLICY_HEAP_TERMINATE_ALWAYS_ON |
                  PROCESS_CREATION_MITIGATION_POLICY_BOTTOM_UP_ASLR_ALWAYS_ON | PROCESS_CREATION_MITIGATION_POLICY_HIGH_ENTROPY_ASLR_ALWAYS_ON |
                  PROCESS_CREATION_MITIGATION_POLICY_EXTENSION_POINT_DISABLE_ALWAYS_ON | PROCESS_CREATION_MITIGATION_POLICY_FONT_DISABLE_ALWAYS_ON |
                  PROCESS_CREATION_MITIGATION_POLICY_IMAGE_LOAD_NO_REMOTE_ALWAYS_ON | PROCESS_CREATION_MITIGATION_POLICY_IMAGE_LOAD_NO_LOW_LABEL_ALWAYS_ON |
                  PROCESS_CREATION_MITIGATION_POLICY_IMAGE_LOAD_PREFER_SYSTEM32_ALWAYS_ON;
#if defined(NDEBUG) && !defined(__SANITIZE_ADDRESS__)
    all |= PROCESS_CREATION_MITIGATION_POLICY_PROHIBIT_DYNAMIC_CODE_ALWAYS_ON | PROCESS_CREATION_MITIGATION_POLICY_BLOCK_NON_MICROSOFT_BINARIES_ALWAYS_ON |
           PROCESS_CREATION_MITIGATION_POLICY_STRICT_HANDLE_CHECKS_ALWAYS_ON;
#endif
    return all;
}

}
