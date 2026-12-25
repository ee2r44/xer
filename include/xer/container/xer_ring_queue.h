#ifndef XER_RING_QUEUE_H_
#define XER_RING_QUEUE_H_

#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <type_traits>
#include "../macro/xer_macro.h"
#include "../memory/xer_construct.h"
#include "../memory/xer_raw_alloc.h"
#include "../algorithm/xer_max.h"
#include "../utility/xer_forward.h"
#include "../utility/xer_move.h"
#include "../bit/xer_bit_ceil.h"

namespace xer {
	template<typename T>
	requires 
	std::is_object_v<T>&&
	(sizeof(T)>0)&&
	std::is_nothrow_destructible_v<T>&&
	(!std::is_array_v<T>) && 
	std::is_same_v<T, std::remove_cv_t<T>>
	class ring_queue {
	private:
		ring_queue(const ring_queue&) = delete;
		ring_queue& operator=(const ring_queue&) = delete;
	private:
		std::size_t begin_;
		std::size_t size_;
		T* ptr_;
		std::size_t capacity_;

		void destroy_units()noexcept {
			if constexpr(!std::is_trivially_destructible_v<T>) {
				const std::size_t Capacity = capacity_;
				const std::size_t Size = size_;
				const std::size_t Begin = begin_;
				T* const Ptr = ptr_;

				const std::size_t Caped = Capacity - Begin;

				if (Size>Caped) {
					::xer::destroy_n(Ptr + Begin, Caped);
					::xer::destroy_n(Ptr, Size - Caped);
				}
				else {
					::xer::destroy_n(Ptr + Begin, Size);
				}
			}
		}

		//assume has_single_bit(new_cap) new_cap is enough(size_<=new_cap)
		bool change_capacity(const std::size_t new_cap)noexcept {
			const std::size_t Capacity = capacity_;
			const std::size_t Size = size_;
			const std::size_t Begin = begin_;
			T* const Ptr = ptr_;



			if constexpr (::xer::reallocable<T>) {
				const bool judge0 = new_cap > Capacity;
				if (judge0|| new_cap - Size >= Begin) {
					constexpr std::size_t GATE = (~static_cast<std::size_t>(0)) / sizeof(T);
					if (new_cap > GATE)return false;
					T* const new_ptr = static_cast<T*>(std::realloc(Ptr, new_cap * sizeof(T)));
					if (new_ptr == nullptr)XER_UNLIKELY return false;

					if (judge0 && Begin > Capacity - Size) {
						std::memcpy(new_ptr+ Capacity, new_ptr, (Begin - (Capacity - Size)) * sizeof(T));
					}

					ptr_ = new_ptr;
					capacity_ = new_cap;
				}
				else {
					T* const new_ptr = ::xer::raw_alloc<T>(new_cap);
					if (new_ptr == nullptr)XER_UNLIKELY return false;

					const std::size_t Caped = Capacity - Begin;

					if (Size > Caped) {
						std::memcpy(new_ptr, Ptr + Begin, Caped * sizeof(T));
						std::memcpy(new_ptr + Caped, Ptr, (Size - Caped) * sizeof(T));
					}
					else {
						std::memcpy(new_ptr, Ptr + Begin, Size * sizeof(T));
					}

					::xer::raw_free(Ptr);
					ptr_ = new_ptr;
					begin_ = 0;
					capacity_ = new_cap;
				}

			}
			else {
				T* const new_ptr = ::xer::raw_alloc<T>(new_cap);
				if (new_ptr == nullptr)XER_UNLIKELY return false;

				const std::size_t Caped = Capacity - Begin;

				if (Size > Caped) {
					::xer::transfer_construct_n(new_ptr, Ptr + Begin, Caped);
					::xer::transfer_construct_n(new_ptr + Caped, Ptr, Size - Caped);
				}
				else {
					::xer::transfer_construct_n(new_ptr, Ptr + Begin, Size);
				}

				::xer::raw_free(Ptr);
				ptr_ = new_ptr;
				begin_ = 0;
				capacity_ = new_cap;
			}

			return true;
		}

	public:
		ring_queue()noexcept:
			begin_(0),
			size_(0),
			ptr_(nullptr),
			capacity_(0){}

		ring_queue(ring_queue&& r)noexcept :
			begin_(r.begin_),
			size_(r.size_),
			ptr_(r.ptr_),
			capacity_(r.capacity_) {
			r.begin_ = 0;
			r.size_ = 0;
			r.ptr_ = nullptr;
			r.capacity_ = 0;
		}

		ring_queue& operator=(ring_queue&& r)noexcept {
			if (this != &r) {
				destroy_units();
				::xer::raw_free(ptr_);

				begin_ = r.begin_;
				size_ = r.size_;
				ptr_ = r.ptr_;
				capacity_ = r.capacity_;

				r.begin_ = 0;
				r.size_ = 0;
				r.ptr_ = nullptr;
				r.capacity_ = 0;
			}
			return *this;
		}

		~ring_queue()noexcept {
			destroy_units();
			::xer::raw_free(ptr_);
		}

		std::size_t size()const noexcept { return size_; }
		std::size_t capacity()const noexcept { return capacity_; }
		bool is_empty()const noexcept { return size_ == 0; }


		bool expand_if_full()noexcept {
			constexpr std::size_t Judge = static_cast<std::size_t>(1) << ((sizeof(std::size_t) << 3) - 1);
			const std::size_t Capacity = capacity_;
			return
				size_ == Capacity ?
				(Capacity == Judge ? false : change_capacity(::xer::max(static_cast<std::size_t>(1), Capacity << 1))) :
				true;
		}

		bool reserve(const std::size_t new_r)noexcept {
			const std::size_t Judge = static_cast<std::size_t>(1) << ((sizeof(std::size_t) << 3) - 1);

			return
				new_r > capacity_ ?
				(new_r > Judge ? false : change_capacity(::xer::bit_ceil(new_r))) :
				true;
		}

		bool shrink_to_fit()noexcept {
			const std::size_t Size = size_;
			if (Size == 0) {
				::xer::raw_free(ptr_);
				ptr_ = nullptr;
				begin_ = 0;
				capacity_ = 0;
				return true;
			}
			else {
				const std::size_t n = ::xer::bit_ceil(Size);
				return
					n < capacity_ ?
					change_capacity(n) :
					true;
			}
		}


		bool push_back(const T& t)noexcept
			requires std::is_nothrow_copy_constructible_v<T> {
			if (!expand_if_full())return false;

			::xer::construct_at(ptr_ + ((begin_ + size_) & (capacity_ - 1)), t);
			size_++;
			return true;
		}

		bool push_back(T&& t)noexcept
			requires std::is_nothrow_move_constructible_v<T> {
			if (!expand_if_full())return false;

			::xer::construct_at(ptr_ + ((begin_ + size_) & (capacity_ - 1)),::xer::move(t));
			size_++;
			return true;
		}

		template<typename...Args>
		requires std::is_nothrow_constructible_v<T,Args...>
		bool emplace_back(Args&&...args)noexcept {
			if (!expand_if_full())return false;

			::xer::construct_at(ptr_ + ((begin_ + size_) & (capacity_ - 1)), ::xer::forward<Args>(args)...);
			size_++;
			return true;
		}

		//assume size_ > 0
		T pop_out_unchecked()noexcept {
			const std::size_t Begin = begin_;
			T*const P = ptr_ + Begin;
			begin_ = (Begin + 1) & (capacity_ - 1);
			size_--;

			if constexpr (std::is_trivially_destructible_v<T>) {
				return ::xer::move(*P);
			}
			else if constexpr (std::is_nothrow_constructible_v<T, T>) {
				T result = ::xer::move(*P);
				::xer::destroy_at(P);
				return result;
			}
			else if constexpr (std::is_nothrow_constructible_v<T,const T&>) {
				T result = *P;
				::xer::destroy_at(P);
				return static_cast<const T&>(result);
			}
			else {
				static_assert(false, "ring-queue-error");
			}
		}

	};
}

#endif