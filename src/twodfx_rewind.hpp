// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef EP128EMU_A02_REWIND_HPP
#define EP128EMU_A02_REWIND_HPP
#include "vm.hpp"
#include "twodfx_core_api.hpp"
#include <array>
#include <cstring>
#include <memory>

namespace Ep128Emu {
  // Immutable two-level page tables share unchanged RAM and framebuffer pages.
  // The owner-thread counter includes shared pages exactly once and a
  // conservative 64-byte allocation/control-block allowance per object.
  class A02Rewind {
    struct Account { size_t bytes; Account() : bytes(0) {} };
    struct Allocation {
      std::shared_ptr<Account> account;
      size_t bytes;
      Allocation(const std::shared_ptr<Account>& a, size_t n)
        : account(a), bytes(n + 64) { account->bytes += bytes; }
      ~Allocation() { account->bytes -= bytes; }
    };
    struct Page : Allocation {
      unsigned char bytes[4096];
      Page(const std::shared_ptr<Account>& a, const void *p)
        : Allocation(a, sizeof(Page)) { std::memcpy(bytes, p, sizeof bytes); }
    };
    struct Leaf : Allocation {
      std::array<std::shared_ptr<const Page>, 32> pages;
      Leaf(const std::shared_ptr<Account>& a, const Leaf *old)
        : Allocation(a, sizeof(Leaf)) { if (old) pages = old->pages; }
    };
   public:
    struct HostState {
      uint16_t line;
      uint8_t command, boundary, used, engine, status;
    };
    struct State : VirtualMachine::RewindDeviceState, Allocation {
      std::array<std::shared_ptr<const Leaf>, 80> leaves;
      HostState host;
      uint64_t generation;
      State(const std::shared_ptr<Account>& a, uint64_t g)
        : Allocation(a, sizeof(State)), generation(g) {}
    };
   private:
    std::shared_ptr<Account> account;
    uint64_t generation;
    mutable std::weak_ptr<const State> previous;
    mutable std::weak_ptr<const Page> zero;
    static const Page *page(const State& s, unsigned i) {
      return s.leaves[i / 32] ? s.leaves[i / 32]->pages[i % 32].get() : 0;
    }
   public:
    A02Rewind() : account(new Account), generation(0) {}
    // Keep the account for outstanding references but reject stale states
    // from a previous power-cycle or full snapshot owner.
    void invalidate() { ++generation; previous.reset(); zero.reset(); }
    size_t memoryUsage() const { return account->bytes; }
    std::shared_ptr<const State> capture(twodfx_emu *d, const HostState& host, const A02CoreApi& api) const {
      const unsigned n = api.rewind_page_count();
      if (n > 80u * 32u) throw Exception("2DFX rewind page limit exceeded");
      std::shared_ptr<const State> old = previous.lock();
      std::shared_ptr<State> next(new State(account,generation));
      next->host = host;
      if (old) next->leaves = old->leaves;
      std::array<std::shared_ptr<Leaf>, 80> changed;
      const unsigned char zeros[4096] = {0};
      unsigned char data[4096];
      for (unsigned i = 0; i < n; ++i) {
        const Page *p = old ? page(*old, i) : 0;
        if (p && !api.rewind_page_dirty(d, i)) continue;
        if (!api.rewind_read_page(d, i, data))
          throw Exception("cannot capture 2DFX rewind page");
        if (p && !std::memcmp(p->bytes, data, sizeof data)) continue;
        std::shared_ptr<const Page> replacement;
        if (!std::memcmp(zeros, data, sizeof data)) {
          replacement = zero.lock();
          if (!replacement) { replacement.reset(new Page(account, data)); zero = replacement; }
        }
        else replacement.reset(new Page(account, data));
        const unsigned leaf = i / 32;
        if (!changed[leaf]) {
          changed[leaf].reset(new Leaf(account, next->leaves[leaf].get()));
          next->leaves[leaf] = changed[leaf];
        }
        changed[leaf]->pages[i % 32] = replacement;
      }
      // Commit only after every allocation and copy succeeded.
      previous = next;
      api.rewind_clean(d);
      return next;
    }
    bool accepts(const std::shared_ptr<const VirtualMachine::RewindDeviceState>& s) const {
      const State *p = dynamic_cast<const State *>(s.get());
      return p && p->account == account && p->generation == generation;
    }
    void restore(twodfx_emu *d, const std::shared_ptr<const State>& target, const A02CoreApi& api) {
      // No allocations and no guest execution. Pages originate in capture().
      std::shared_ptr<const State> old = previous.lock();
      const unsigned n = api.rewind_page_count();
      for (unsigned i = 0; i < n; ++i) {
        const Page *p = page(*target, i);
        if (!p)
          throw Exception("missing 2DFX rewind page");
        if ((!old || page(*old, i) != p || api.rewind_page_dirty(d, i))
            && !api.rewind_write_page(d, i, p->bytes))
          throw Exception("cannot restore 2DFX rewind page");
      }
      previous = target;
      api.rewind_clean(d);
    }
  };
}
#endif
