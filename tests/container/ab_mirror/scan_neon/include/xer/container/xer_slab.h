#ifndef XER_SLAB_H_
#define XER_SLAB_H_


#include <cstddef>
#include <type_traits>

#include "../macro/xer_macro.h"
#include "../memory/xer_raw_alloc.h"
#include "../algorithm/xer_max.h"
#include "../numeric/xer_add_overflow.h"
#include "../utility/xer_move.h"
#include "xer_vector.h"

namespace xer {

	template<typename T>
	requires 
	std::is_object_v<T>&&
	(sizeof(T)>0)
	class slab {
	private:
		slab(const slab&) = delete;
		slab& operator=(const slab&) = delete;

		union alignas(::xer::max(alignof(T),alignof(void*))) Node {
			Node* next;
			char data[sizeof(T)];
		};
		static constexpr std::size_t NPP = 4096 / sizeof(Node) + 1;

		Node* free_list_;
		std::size_t page_cap_;
		::xer::vector<Node*>pages_;

		//assume free_list_ == nullptr
		bool increase_page()noexcept {
			if (!pages_.expand_if_full())XER_UNLIKELY return false;
			Node* const temp = ::xer::raw_alloc<Node>(page_cap_);
			if (temp == nullptr)XER_UNLIKELY return false;
			Node* pi = temp;
			Node*const pEnd = temp + page_cap_ - 1;
			for (;pi < pEnd;pi++) {
				pi->next = pi + 1;
			}
			pi->next = nullptr;
			pages_.push_back_unchecked(temp);
			free_list_ = temp;

			const std::size_t a = ::xer::max(static_cast<std::size_t>(1), page_cap_ >> 1);
			if (!::xer::add_overflow(a, page_cap_))page_cap_ += a;
			return true;
		}
	public:
		slab()noexcept:
			free_list_(nullptr),
			page_cap_(NPP),
			pages_(){}

		~slab()noexcept {
			for (const auto p : pages_) {
				::xer::raw_free(p);
			}
		}

		slab(slab&& s)noexcept :
			free_list_(s.free_list_),
			page_cap_(s.page_cap_),
			pages_(::xer::move(s.pages_)) {
			s.free_list_ = nullptr;
			s.page_cap_ = NPP;
		}

		slab& operator=(slab&& s)noexcept {
			if (this != &s) {
				for (const auto p : pages_) {
					::xer::raw_free(p);
				}

				free_list_ = s.free_list_;
				page_cap_ = s.page_cap_;
				pages_ = ::xer::move(s.pages_);
				s.free_list_ = nullptr;
				s.page_cap_ = NPP;
			}
			return *this;
		}


		T* get()noexcept {
			if (free_list_ == nullptr && (!increase_page()))XER_UNLIKELY return nullptr;
			T* const result = reinterpret_cast<T*>(free_list_);
			free_list_ = free_list_->next;
			return result;
		}

		void give_back(T*XER_RESTRICT const p)noexcept {
			if (p == nullptr)return;
			give_back_unchecked(p);
		}

		//assume p != nullptr
		void give_back_unchecked(T*XER_RESTRICT const p)noexcept {
			reinterpret_cast<Node*>(p)->next = free_list_;
			free_list_ = reinterpret_cast<Node*>(p);
		}

	};
}

#endif