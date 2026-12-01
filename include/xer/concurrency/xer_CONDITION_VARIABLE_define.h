#ifndef XER_CONDITION_VARIABLE_DEFINE_H_
#define XER_CONDITION_VARIABLE_DEFINE_H_

#include "../macro/xer_macro.h"

#include "xer_SRWLOCK_define.h"


#if XER_PLATFORM(WINDOWS)
#	if !defined(_SYNCHAPI_H_)
extern "C" {
	struct XER_CONDITION_VARIABLE { void* Ptr; };
	__declspec(dllimport) void __stdcall InitializeConditionVariable(XER_CONDITION_VARIABLE*);
	__declspec(dllimport) void __stdcall WakeConditionVariable(XER_CONDITION_VARIABLE*);
	__declspec(dllimport) void __stdcall WakeAllConditionVariable(XER_CONDITION_VARIABLE*);


	__declspec(dllimport) int __stdcall
		SleepConditionVariableSRW(
			XER_CONDITION_VARIABLE*,
			XER_SRWLOCK*,
			unsigned long /* dwMilliseconds */,
			unsigned long /* Flags */);
}
#	else
using XER_CONDITION_VARIABLE = CONDITION_VARIABLE;
#	endif
#endif

#endif