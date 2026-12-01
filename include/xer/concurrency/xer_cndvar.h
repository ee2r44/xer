#ifndef XER_CNDVAR_H_
#define XER_CNDVAR_H_

#include "xer_mutex.h"

#if XER_PLATFORM(WINDOWS)
#	include "xer_CONDITION_VARIABLE_define.h"
#elif XER_PLATFORM(POSIX)
#	include <pthread.h>
#else
static_assert(__has_include(<threads.h>), "platform need to support threads.h");
#	include <threads.h>
#endif

namespace xer {
	namespace details_ {
#if XER_PLATFORM(WINDOWS)
		using cndvar_t = XER_CONDITION_VARIABLE;

		inline bool cndvar_init(cndvar_t* const XER_RESTRICT pc)noexcept {
			InitializeConditionVariable(pc);
			return true;
		}

		inline bool cndvar_wait(cndvar_t* const XER_RESTRICT pc,mutex_t*const XER_RESTRICT pm)noexcept {
			
			return SleepConditionVariableSRW(
				pc,
				pm,
				~static_cast<unsigned long>(0),
				0
			) != 0;
		}

		inline bool cndvar_signal(cndvar_t* const XER_RESTRICT pc)noexcept {
			WakeConditionVariable(pc);
			return true;
		}

		inline bool cndvar_broadcast(cndvar_t* const XER_RESTRICT pc)noexcept {
			WakeAllConditionVariable(pc);
			return true;
		}

		inline bool cndvar_destroy(cndvar_t* const XER_RESTRICT pc)noexcept {
			return true;
		}
#elif XER_PLATFORM(POSIX)
		using cndvar_t = pthread_cond_t;

		inline bool cndvar_init(cndvar_t* const XER_RESTRICT pc)noexcept {
			return pthread_cond_init(pc, nullptr) == 0;
		}

		inline bool cndvar_wait(cndvar_t* const XER_RESTRICT pc, mutex_t* const XER_RESTRICT pm)noexcept {

			return pthread_cond_wait(pc, pm) == 0;
		}

		inline bool cndvar_signal(cndvar_t* const XER_RESTRICT pc)noexcept {
			return pthread_cond_signal(pc) == 0;
		}

		inline bool cndvar_broadcast(cndvar_t* const XER_RESTRICT pc)noexcept {
			return pthread_cond_broadcast(pc) == 0;
		}

		inline bool cndvar_destroy(cndvar_t* const XER_RESTRICT pc)noexcept {
			return pthread_cond_destroy(pc) == 0;
		}

#else
		using cndvar_t = cnd_t;

		inline bool cndvar_init(cndvar_t* const XER_RESTRICT pc)noexcept {
			return cnd_init(pc) == thrd_success;
		}

		inline bool cndvar_wait(cndvar_t* const XER_RESTRICT pc, mutex_t* const XER_RESTRICT pm)noexcept {

			return cnd_wait(pc, pm) == thrd_success;
		}

		inline bool cndvar_signal(cndvar_t* const XER_RESTRICT pc)noexcept {
			return cnd_signal(pc) == thrd_success;
		}

		inline bool cndvar_broadcast(cndvar_t* const XER_RESTRICT pc)noexcept {
			return cnd_broadcast(pc) == thrd_success;
		}

		inline bool cndvar_destroy(cndvar_t* const XER_RESTRICT pc)noexcept {
			cnd_destroy(pc);
			return true;
		}

#endif
	}
}

#endif