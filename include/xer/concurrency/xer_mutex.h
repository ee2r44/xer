#ifndef XER_MUTEX_H_
#define XER_MUTEX_H_

#include "../macro/xer_macro.h"

#if XER_PLATFORM(WINDOWS)
#	include "xer_SRWLOCK_define.h"
#elif XER_PLATFORM(POSIX)
#	include <pthread.h>
#else
static_assert(__has_include(<threads.h>), "platform need to support threads.h");
#	include <threads.h>
#endif

namespace xer {
	namespace details_ {
#if XER_PLATFORM(WINDOWS)
		using mutex_t = XER_SRWLOCK;

		inline bool mutex_init(mutex_t* const XER_RESTRICT pm)noexcept {
			InitializeSRWLock(pm);
			return true;
		}

		inline bool mutex_lock(mutex_t* const XER_RESTRICT pm)noexcept {
			AcquireSRWLockExclusive(pm);
			return true;
		}

		inline bool mutex_trylock(mutex_t* const XER_RESTRICT pm)noexcept {
			return TryAcquireSRWLockExclusive(pm) != 0;
		}

		inline bool mutex_unlock(mutex_t* const XER_RESTRICT pm)noexcept {
			ReleaseSRWLockExclusive(pm);
			return true;
		}

		inline bool mutex_destroy(mutex_t* const XER_RESTRICT pm)noexcept {
			return true;
		}

#elif XER_PLATFORM(POSIX)
		using mutex_t = pthread_mutex_t;

		inline bool mutex_init(mutex_t* const XER_RESTRICT pm)noexcept {
			return pthread_mutex_init(pm, nullptr) == 0;
		}

		inline bool mutex_lock(mutex_t* const XER_RESTRICT pm)noexcept {
			return pthread_mutex_lock(pm) == 0;
		}

		inline bool mutex_trylock(mutex_t* const XER_RESTRICT pm)noexcept {
			return pthread_mutex_trylock(pm) == 0;
		}

		inline bool mutex_unlock(mutex_t* const XER_RESTRICT pm)noexcept {
			return pthread_mutex_unlock(pm) == 0;
		}

		inline bool mutex_destroy(mutex_t* const XER_RESTRICT pm)noexcept {
			return pthread_mutex_destroy(pm) == 0;
		}
#else
		using mutex_t = mtx_t;

		inline bool mutex_init(mutex_t* const XER_RESTRICT pm)noexcept {
			return mtx_init(pm,mtx_plain) == thrd_success;
		}

		inline bool mutex_lock(mutex_t* const XER_RESTRICT pm)noexcept {
			return mtx_lock(pm) == thrd_success;
		}

		inline bool mutex_trylock(mutex_t* const XER_RESTRICT pm)noexcept {
			return mtx_trylock(pm) == thrd_success;
		}

		inline bool mutex_unlock(mutex_t* const XER_RESTRICT pm)noexcept {
			return mtx_unlock(pm) == thrd_success;
		}

		inline bool mutex_destroy(mutex_t* const XER_RESTRICT pm)noexcept {
			mtx_destroy(pm);
			return true;
		}
#endif
	}

}

#endif