// Host-only rewind memory: immutable 256-byte pages, owner-thread accounting.
#ifndef EP128EMU_REWIND_MEMORY_HPP
#define EP128EMU_REWIND_MEMORY_HPP
#include "rewind_memory_state.hpp"
#include <array>
#include <cstring>
#include <memory>
namespace Ep128Emu {
class RewindMemory {
  struct Account { size_t bytes; Account() : bytes(0) {} };
  struct Allocation {
    std::shared_ptr<Account> account;
    size_t bytes;
    Allocation(const std::shared_ptr<Account>& a, size_t n)
      : account(a), bytes(n + 64) { account->bytes += bytes; }
    ~Allocation() { account->bytes -= bytes; }
  };
  struct Page : Allocation {
    unsigned char data[256];
    Page(const std::shared_ptr<Account>& a, const unsigned char *p)
      : Allocation(a, sizeof(Page)) { std::memcpy(data, p, sizeof data); }
  };
  struct Segment : Allocation {
    std::array<std::shared_ptr<const Page>, 64> pages;
    bool rom;
    Segment(const std::shared_ptr<Account>& a, const Segment *old, bool isROM)
      : Allocation(a, sizeof(Segment)), rom(isROM) {
      if (old) pages = old->pages;
    }
  };
  struct Group : Allocation {
    std::array<std::shared_ptr<const Segment>, 16> segments;
    Group(const std::shared_ptr<Account>& a, const Group *old)
      : Allocation(a, sizeof(Group)) { if (old) segments = old->segments; }
  };
  struct State : RewindMemoryState, Allocation {
    std::array<std::shared_ptr<const Group>, 16> groups;
    std::array<unsigned char, 4> mapping;
    State(const std::shared_ptr<Account>& a, uint64_t g)
      : RewindMemoryState(a.get(), g), Allocation(a, sizeof(State)) {}
  };
  std::shared_ptr<Account> account;
  uint64_t generation;
  mutable std::weak_ptr<const State> previous;
  mutable std::weak_ptr<const Page> uniform[2];
  static const Segment *segment(const State& state, unsigned s) {
    const Group *group = state.groups[s >> 4].get();
    return group ? group->segments[s & 15].get() : 0;
  }
public:
  RewindMemory() : account(new Account), generation(0) {}
  void invalidate() { ++generation; forget(); }
  // Outstanding recovery checkpoints retain their owner and generation.
  void forget() { previous.reset(); uniform[0].reset(); uniform[1].reset(); }
  size_t memoryUsage() const { return account->bytes; }
  std::shared_ptr<const RewindMemoryState> capture(
      unsigned char *const *data, const bool *rom,
      const unsigned char *mapping, unsigned char *dirty) const {
    std::shared_ptr<const State> old = previous.lock();
    std::shared_ptr<State> next(new State(account, generation));
    if (old) next->groups = old->groups;
    std::array<std::shared_ptr<Group>, 16> changedGroups;
    std::memcpy(next->mapping.data(), mapping, 4);
    for (unsigned s = 0; s < 256; ++s) {
      if (!data[s]) continue; // Layout replacements invalidate the generation.
      const Segment *before = old ? segment(*old, s) : 0;
      // Preserve the write path. Skip all 64 shared_ptr lookups on a clean segment.
      static const unsigned char clean[64] = {};
      if (before && !std::memcmp(dirty + s * 64, clean, sizeof clean)) continue;
      std::shared_ptr<Segment> changed;
      for (unsigned p = 0; p < 64; ++p) {
        const Page *page = before ? before->pages[p].get() : 0;
        if (page && !dirty[s * 64 + p]) continue;
        const unsigned char *input = data[s] + p * 256;
        if (page && !std::memcmp(page->data, input, 256)) continue;
        std::shared_ptr<const Page> replacement;
        const unsigned char value = input[0];
        if (value == 0 || value == 255) {
          unsigned n = 1;
          while (n < 256 && input[n] == value) ++n;
          if (n == 256) {
            replacement = uniform[value != 0].lock();
            if (!replacement) {
              replacement.reset(new Page(account, input));
              uniform[value != 0] = replacement;
            }
          }
        }
        if (!replacement) replacement.reset(new Page(account, input));
        if (!changed) {
          changed.reset(new Segment(account, before, rom[s]));
          const unsigned group = s >> 4;
          if (!changedGroups[group]) {
            changedGroups[group].reset(new Group(account, next->groups[group].get()));
            next->groups[group] = changedGroups[group];
          }
          changedGroups[group]->segments[s & 15] = changed;
        }
        changed->pages[p] = replacement;
      }
    }
    // Publish only a complete capture. Failed allocation leaves dirty bits set.
    previous = next;
    std::memset(dirty, 0, 256 * 64);
    return next;
  }
  bool accepts(const std::shared_ptr<const RewindMemoryState>& checkpoint,
               unsigned char *const *data, const bool *rom) const {
    const State *s = dynamic_cast<const State *>(checkpoint.get());
    if (!s || s->account != account || s->generation != generation) return false;
    for (unsigned i = 0; i < 256; ++i) {
      const Segment *entry = segment(*s, i);
      if (bool(entry) != bool(data[i])) return false;
      if (entry && entry->rom != rom[i]) return false;
    }
    return true;
  }
  void restore(const std::shared_ptr<const RewindMemoryState>& checkpoint,
               unsigned char *const *data, const bool *rom,
               unsigned char *dirty, unsigned char *mapping) {
    if (!accepts(checkpoint, data, rom)) throw Exception("stale RAM rewind checkpoint");
    const State *target = static_cast<const State *>(checkpoint.get());
    std::shared_ptr<const State> old = previous.lock();
    for (unsigned s = 0; s < 256; ++s) {
      if (!data[s]) continue;
      const Segment *before = old ? segment(*old, s) : 0;
      const Segment& after = *segment(*target, s);
      for (unsigned p = 0; p < 64; ++p) {
        const Page *page = after.pages[p].get();
        if (!before || before->pages[p].get() != page || dirty[s * 64 + p])
          std::memcpy(data[s] + p * 256, page->data, 256);
      }
    }
    std::memcpy(mapping, target->mapping.data(), 4);
    previous = std::static_pointer_cast<const State>(checkpoint);
    std::memset(dirty, 0, 256 * 64);
  }
};
}
#endif
