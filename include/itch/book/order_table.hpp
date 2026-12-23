#pragma once

#include <bit>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <vector>

namespace itch::book {

// Finds the slot of an order by its number. One flat array: an entry is where its number says, or
// in the next free place after that. Removing an order moves the entries behind it back, so there
// are no markers for removed ones and a search ends at the first free place.
//
// Nearly every message needs a lookup that isn't in the processor's cache, so what counts is how
// few places in memory it touches: one here, where a general hash map touches several to remove
// something. At least half of the array stays free, which keeps searches short.
//
// Memory is only allocated when there are more orders than ever before.
class OrderTable {
 public:
  using Slot = std::uint32_t;
  static constexpr Slot kNoSlot = std::numeric_limits<Slot>::max();

  OrderTable() : entries_(kFirstSize) {}

  // kNoSlot when the number isn't there.
  Slot find(std::uint64_t reference) const { return entries_[place_of(reference)].slot; }

  // Returns false and changes nothing when the number is there already. The slot can't be kNoSlot.
  bool insert(std::uint64_t reference, Slot slot) {
    std::size_t place = place_of(reference);
    if (entries_[place].slot != kNoSlot) {
      return false;
    }
    if ((size_ + 1) * 2 > entries_.size()) {
      grow();
      place = place_of(reference);
    }
    entries_[place] = {reference, slot};
    ++size_;
    return true;
  }

  // Nothing happens when the number isn't there.
  void erase(std::uint64_t reference) {
    std::size_t hole = place_of(reference);
    if (entries_[hole].slot == kNoSlot) {
      return;
    }
    --size_;
    // An entry behind the hole moves into it, unless that would put it before its own first place.
    for (std::size_t place = next(hole); entries_[place].slot != kNoSlot; place = next(place)) {
      const std::size_t from_first = (place - first_place(entries_[place].reference)) & mask();
      const std::size_t from_hole = (place - hole) & mask();
      if (from_first >= from_hole) {
        entries_[hole] = entries_[place];
        hole = place;
      }
    }
    entries_[hole].slot = kNoSlot;
  }

  std::size_t size() const { return size_; }

 private:
  struct Entry {
    std::uint64_t reference = 0;
    Slot slot = kNoSlot;  // kNoSlot: this place is free
  };
  static constexpr std::size_t kFirstSize = 1024;  // always a power of two

  std::size_t mask() const { return entries_.size() - 1; }
  std::size_t next(std::size_t place) const { return (place + 1) & mask(); }

  // Where a search for this number starts: the top bits of a multiplication by 2^64 divided by the
  // golden ratio, which spreads numbers that follow each other evenly.
  std::size_t first_place(std::uint64_t reference) const {
    return static_cast<std::size_t>((reference * 0x9E3779B97F4A7C15U) >> shift_);
  }

  // The place of this number, or the free place where it belongs.
  std::size_t place_of(std::uint64_t reference) const {
    std::size_t place = first_place(reference);
    while (entries_[place].slot != kNoSlot && entries_[place].reference != reference) {
      place = next(place);
    }
    return place;
  }

  void grow() {
    std::vector<Entry> old(entries_.size() * 2);
    old.swap(entries_);
    --shift_;
    for (const Entry& entry : old) {
      if (entry.slot != kNoSlot) {
        entries_[place_of(entry.reference)] = entry;
      }
    }
  }

  std::vector<Entry> entries_;
  int shift_ = 64 - std::countr_zero(kFirstSize);
  std::size_t size_ = 0;
};

}  // namespace itch::book
