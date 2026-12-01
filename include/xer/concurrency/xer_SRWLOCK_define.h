#ifndef XER_SRWLOCK_DEFINE_H_
#define XER_SRWLOCK_DEFINE_H_

#include "../macro/xer_macro.h"

#if XER_PLATFORM(WINDOWS)
#	if !defined(_SYNCHAPI_H_)
extern "C" {
	struct XER_SRWLOCK { void* Ptr; };
	__declspec(dllimport) void __stdcall InitializeSRWLock(XER_SRWLOCK*);
	__declspec(dllimport) void __stdcall AcquireSRWLockExclusive(XER_SRWLOCK*);
	__declspec(dllimport) void __stdcall ReleaseSRWLockExclusive(XER_SRWLOCK*);
	__declspec(dllimport) void __stdcall AcquireSRWLockShared(XER_SRWLOCK*);
	__declspec(dllimport) void __stdcall ReleaseSRWLockShared(XER_SRWLOCK*);
	__declspec(dllimport) unsigned char __stdcall TryAcquireSRWLockExclusive(XER_SRWLOCK*);
	__declspec(dllimport) unsigned char __stdcall TryAcquireSRWLockShared(XER_SRWLOCK*);
}
#	else
using XER_SRWLOCK = SRWLOCK;
#	endif
#endif

#endif