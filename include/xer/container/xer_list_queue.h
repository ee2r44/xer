#ifndef XER_LIST_QUEUE_H_
#define XER_LIST_QUEUE_H_

#include <type_traits>
#include <bit>
#include "../utility/xer_move.h"
#include "../memory/xer_construct.h"
#include "../memory/xer_addressof.h"
#include "xer_slab.h"

namespace xer {
	template<typename T>
	requires 
	std::is_object_v<T>&&
	(sizeof(T)>0)&&
	std::is_nothrow_destructible_v<T>
	class list_queue {
	private:
		list_queue(const list_queue&) = delete;
		list_queue& operator=(const list_queue&) = delete;

		struct Node {
			Node* next_;
			T data_;
		};
	private:
		Node* list_;
		slab<T> slab_;
	public:
		list_queue()noexcept:
			list_(nullptr),
			slab_(){}

		list_queue(list_queue&& l)noexcept :
			list_(l.list_),
			slab_(::xer::move(l.slab_)) {
			l.list_ = nullptr;
		}

		list_queue& operator=(list_queue&& l)noexcept {
			if (this != &l) {
				for (Node* pi = list_; pi != nullptr; pi = pi->next_) {
					::xer::destroy_at(::xer::addressof(pi->data_));
				}

				list_ = l.list_;
				slab_ = ::xer::move(l.slab_);

				l.list_ = nullptr;
			}
			return *this;
		}

		~list_queue()noexcept {
			for (Node* pi = list_; pi != nullptr; pi = pi->next_) {
				::xer::destroy_at(::xer::addressof(pi->data_));
			}
		}

		bool push_back(const T& t)noexcept
			requires std::is_nothrow_copy_constructible_v<T> {

		}
	};
}

#endif