#ifndef XER_CSR_GRAPH_H_
#define XER_CSR_GRAPH_H_


#include <cstddef>
#include <cstdint>
#include <cstring>
#include <cstdio>
#include <type_traits>
#include "../macro/xer_macro.h"
#include "../utility/xer_move.h"
#include "../algorithm/xer_max.h"
#include "../bit/xer_byteswap.h"
#include "xer_vector.h"
#include "xer_span.h"

namespace xer {

	template<typename Int>
	requires
	std::is_unsigned_v<Int>&&(!std::is_same_v<Int,bool>)
	class csr_graph {
	private:
		csr_graph(const csr_graph&) = delete;
		csr_graph& operator=(const csr_graph&) = delete;
	private:
		std::size_t icount_;
		::xer::vector<std::size_t>offsets_;
		::xer::vector<Int>graph_;

	public:
		csr_graph()noexcept :
			icount_(0),
			offsets_(),
			graph_() {}

		csr_graph(csr_graph&& c)noexcept :
			icount_(c.icount_),
			offsets_(::xer::move(c.offsets_)),
			graph_(::xer::move(c.graph_)) {
			c.icount_ = 0;
		}

		csr_graph& operator=(csr_graph&& c)noexcept {
			if (this != &c) {
				icount_ = c.icount_;
				offsets_ = ::xer::move(c.offsets_);
				graph_ = ::xer::move(c.graph_);
				c.icount_ = 0;
			}
			return *this;
		}

		~csr_graph()noexcept = default;

		//l -> r
		bool push_edge(const Int l, const Int r)noexcept {
			const Int M0 = ::xer::max(l, r);
			if constexpr (sizeof(Int) >= sizeof(std::size_t)) {
				constexpr std::size_t mask0 = (~static_cast<std::size_t>(0)) - 1;
				if (M0 >= mask0)return false;
			}
			const std::size_t M1 = static_cast<std::size_t>(M0) + 1;

			if (M1 > icount_) {
				if (!offsets_.resize(M1 + 1))XER_UNLIKELY return false;
				//n < mask
				if (icount_ > 0) {
					const std::size_t End = offsets_[icount_];
					for (std::size_t i = icount_ + 1; i <= M1; i++) {
						offsets_[i] = End;
					}
				}
				icount_ = M1;
			}



			std::size_t iEnd0 = offsets_[l];
			const std::size_t iEnd1 = offsets_[static_cast<std::size_t>(l)+1];
			for (; iEnd0 < iEnd1; iEnd0++) {
				if (graph_[iEnd0] > r)break;
				else if (graph_[iEnd0] == r)return true;
			}

			constexpr std::size_t mask1 = ~static_cast<std::size_t>(0);
			const std::size_t N = graph_.size();
			if (N == mask1 || (!graph_.resize(N + 1)))XER_UNLIKELY return false;
			if (graph_.size() > 0) {
				Int* const p = graph_.data() + iEnd0;
				std::memmove(p + 1, p, (N - iEnd0) * sizeof(Int));
			}
			graph_[iEnd0] = r;

			for (std::size_t i = static_cast<std::size_t>(l) + 1; i <= icount_; i++) {
				offsets_[i]++;
			}
			return true;
		}

		//l -> r
		bool if_edge_exist(const Int l, const Int r)const noexcept {
			const Int M = ::xer::max(l, r);
			if constexpr (sizeof(Int) >= sizeof(std::size_t)) {
				constexpr std::size_t mask = (~static_cast<std::size_t>(0)) - 1;
				if (M >= mask)return false;
			}
			if (M >= icount_)return false;

			std::size_t iEnd0 = offsets_[l];
			const std::size_t iEnd1 = offsets_[static_cast<std::size_t>(l) + 1];
			for (; iEnd0 < iEnd1; iEnd0++) {
				if (graph_[iEnd0] == r)return true;
				else if (graph_[iEnd0] > r)break;
			}

			return false;
		}

		bool pop_edge(const Int l, const Int r)noexcept {
			const Int M = ::xer::max(l, r);
			if constexpr (sizeof(Int) >= sizeof(std::size_t)) {
				constexpr std::size_t mask = (~static_cast<std::size_t>(0)) - 1;
				if (M >= mask)return false;
			}
			if (M >= icount_)return false;

			std::size_t iEnd0 = offsets_[l];
			const std::size_t iEnd1 = offsets_[static_cast<std::size_t>(l) + 1];
			for (; iEnd0 < iEnd1; iEnd0++) {
				if (graph_[iEnd0] == r)goto l_success;
				else if (graph_[iEnd0] > r)break;
			}
			return false;

		l_success:
			//graph_.size() > 0
			for (std::size_t i = static_cast<std::size_t>(l) + 1; i <= icount_; i++) {
				offsets_[i]--;
			}
			const std::size_t N = graph_.size() - 1;
			Int* const p = graph_.data() + iEnd0;
			std::memmove(p, p + 1, (N - iEnd0) * sizeof(Int));
			graph_.erase_last_unchecked();

			return true;
		}

		::xer::span<Int, true> get_out_neighbors(const Int i)const noexcept {
			if (i >= icount_)return ::xer::span<Int, true>{};

			//i < icount <= (~static_cast<std::size_t>(0))-1
			const std::size_t L = offsets_[i];
			const std::size_t R = offsets_[static_cast<std::size_t>(i) + 1];

			return
				::xer::span<Int, true>{
				graph_.data() + L,
					R - L
			};

		}

		//0f0001

		bool load(std::FILE*const f)noexcept {
			if (f == nullptr)return false;
			csr_graph c;

			int buf;
			if (std::fread(&buf, sizeof(int), 1, f) != 1)return false;

			constexpr int mark = 0x01000000;
			if (buf != 1 && buf != mark)return false;
			const bool judge = buf == mark;
			
			if (std::fread(&(c.icount_), sizeof(std::size_t), 1, f) != 1)return false;
			if (judge)c.icount_ = ::xer::byteswap(c.icount_);
			constexpr std::size_t mask = [](){
				if constexpr (sizeof(Int) < sizeof(std::size_t)) {
					return static_cast<std::size_t>(1) << (sizeof(Int) * 8);
				}
				else {
					return (~static_cast<std::size_t>(0)) - 1;
				}
				}();
			if (c.icount_ > mask)return false;

			if (c.icount_ > 0) {
				const std::size_t N0 = c.icount_ + 1;
				if ((!c.offsets_.uninitialized_resize(N0)) ||
					std::fread(c.offsets_.data(), sizeof(std::size_t), N0, f) != N0)return false;
				if (judge) {
					for (std::size_t i = 0; i < N0; i++) {
						c.offsets_[i] = ::xer::byteswap(c.offsets_[i]);
					}
				}

				if (c.offsets_[0] != 0)return false;
				for (std::size_t i = 1; i < c.icount_; i++) {
					if (c.offsets_[i] > c.offsets_[i + 1])return false;
				}

				const std::size_t N1 = c.offsets_[c.icount_];

				if (N1 > 0) {
					if ((!c.graph_.uninitialized_resize(N1)) ||
						std::fread(c.graph_.data(), sizeof(Int), N1, f) != N1)return false;
					if (judge) {
						for (std::size_t i = 0; i < N1; i++) {
							c.graph_[i] = ::xer::byteswap(c.graph_[i]);
						}
					}

					for (std::size_t i = 0; i < c.icount_; i++) {
						const std::size_t R = c.offsets_[i + 1];
						for (std::size_t L = c.offsets_[i]; L < R; L++) {
							const Int n0 = c.graph_[L];
							if (n0 >= c.icount_ ||
								(L < R - 1 && n0 >= c.graph_[L + 1]))return false;
						}
					}
				}

			}
			*this = ::xer::move(c);

			return true;
		}


		bool store(std::FILE* const f)const noexcept {
			if (f == nullptr)return false;

			const int o = 1;

			if (std::fwrite(&o, sizeof(int), 1, f) != 1 ||
				std::fwrite(&icount_, sizeof(std::size_t), 1, f) != 1)return false;


			if (icount_ > 0) {
				if (std::fwrite(offsets_.data(), sizeof(std::size_t), offsets_.size(), f) != offsets_.size() ||
					(graph_.size()>0 
						&& std::fwrite(graph_.data(), sizeof(Int), graph_.size(), f) != graph_.size()
						)
					)return false;
			}

			return true;
		}
	};
}

#endif