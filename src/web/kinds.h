// LeakD Env Logger - by Prostone - leakd.fr
#pragma once

namespace web {

enum Kind {
    kStart, kGet, kSet, kCall, kReturn, kHook, kConnect, kDisconnect, kEnter, kLeave,
    kHttp, kError, kPrint, kWarn, kString, kLoad, kUnimplemented, kLimit, kEnd, kOperation, kHint, kUse, kWindow, kLibrary, kRepeat, kOther, kKindCount
};
extern const char* const kKindNames[kKindCount];

}
