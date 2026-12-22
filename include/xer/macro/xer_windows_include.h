#ifndef XER_WINDOWS_INCLUDE_H_
#define XER_WINDOWS_INCLUDE_H_

#include "xer_macro.h"

#if XER_PLATFORM(WINDOWS)
#	ifndef WIN32_LEAN_AND_MEAN
#		define WIN32_LEAN_AND_MEAN
#	endif
#	ifndef NOMINMAX
#		define NOMINMAX
#	endif
#	include <Windows.h>
#endif

#endif