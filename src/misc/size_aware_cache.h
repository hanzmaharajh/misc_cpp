#pragma once

#include <algorithm>
#include <array>
#include <cassert>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <iterator>
#include <list>
#include <map>
#include <numeric>
#include <stdexcept>
#include <type_traits>
#include <utility>
#include <vector>

#include "always_false.h"
#include "log2.h"

namespace misc {

/// @brief Which entries an LRUCache evicts first when it runs over budget
enum class CachingStrategy : uint8_t {
  /// @brief Basic LRU. Evicts whatever was used least recently.
  LRU,

  /// @brief Size Aware LRU. Favours evicting larger elements.
  SizeAwareLRU,

  /// @brief Size and Popularity Aware. Favours evicting larger and less
  /// accessed elements.
  SizeAndPopularityAwareLRU
};

// TODO: Consider if SizeCalculator is the best approach. The size could be
// supplied on insertion instead.

/// @brief A cache with a size budget rather than an entry-count limit.
///
/// The "size" of a value is whatever SizeCalculatorType reports for it. Once
/// the summed size passes @c high_watermark the cache evicts entries until
/// it is back under @c low_watermark. Which entries go depends on
/// CacheStrategy.
/// @tparam Key The key type
/// @tparam Value The cached type
/// @tparam CacheStrategy Which eviction strategy to use
/// @tparam SizeCalculatorType A function object returning a Value's size
/// @tparam Compare The key ordering
/// @tparam ClockType The clock used for idle times. It needs now(),
/// time_point and duration.
template <typename Key, typename Value, CachingStrategy CacheStrategy,
          typename SizeCalculatorType, typename Compare = std::less<Key>,
          typename ClockType = std::chrono::steady_clock>
class LRUCache {
 public:
  /// @brief What insert() takes: a key and the value to cache under it
  using value_type = std::pair<Key, Value>;

  /// @brief The type sizes and watermarks are measured in
  using cache_size_type = size_t;

 protected:
  // Forward declaration
  struct ElementLocator;

  // Represents a cached value and the information about it required to work the
  // caching strategy.
  //
  // Each caching strategy's elements will derive from this.
  struct BaseElement {
    Value value;
    cache_size_type size;

    using map_iterator_type =
        typename std::map<Key, ElementLocator, Compare>::iterator;
    map_iterator_type map_it;

   protected:
    BaseElement(Value v, cache_size_type s,
                typename BaseElement::map_iterator_type it)
        : value(std::move(v)), size(s), map_it(it) {}
  };

  struct LRUStrategy {
    struct Element : public BaseElement {
      Element(Value v, cache_size_type s,
              typename BaseElement::map_iterator_type it)
          : BaseElement(std::move(v), s, it) {}
      void touch() {
        // Do nothing
      }
    };

    constexpr static const size_t NUM_BUCKETS = 1;

    [[nodiscard]] static size_t get_bucket_ind(const Element&) { return 0; }
    static constexpr bool elements_change_buckets = false;
  };

  struct SizeAwareLRUStrategy {
    struct Element : public BaseElement {
      typename ClockType::time_point last_access_time;

      Element(Value v, cache_size_type s,
              typename BaseElement::map_iterator_type it)
          : BaseElement(std::move(v), s, it) {
        touch();
      }
      void touch() { last_access_time = ClockType::now(); }
    };

    // Somewhat arbitrary number of buckets.
    // 32 seems reasonable, elements must be quite large to exceed that bucket.
    constexpr static const size_t NUM_BUCKETS = 32;

    [[nodiscard]] static size_t get_bucket_ind(const Element& e) {
      // log2(0) is undefined
      if (e.size == 0) return 0;

      auto v = misc::log2(e.size);
      return std::min<size_t>(static_cast<size_t>(v), NUM_BUCKETS - 1);
    }
    static constexpr bool elements_change_buckets = true;
  };

  struct SizeAndPopularityAwareLRUStrategy {
    struct Element : public BaseElement {
      typename ClockType::time_point last_access_time;
      size_t hits = 0;

      Element(Value v, cache_size_type s,
              typename BaseElement::map_iterator_type it)
          : BaseElement(std::move(v), s, it) {
        touch();
      }

      void touch() {
        last_access_time = ClockType::now();
        ++hits;
      }
    };

    // Somewhat arbitrary number of buckets.
    // 32 seems reasonable, elements must be quite large to exceed that bucket.
    constexpr static const size_t NUM_BUCKETS = 32;

    [[nodiscard]] static size_t get_bucket_ind(const Element& e) {
      // log2(0) is undefined
      if (e.size == 0) return 0;

      // hits is always greater than 0

      // log2(e.size / e.hits) = log2(e.size) - log2(e.hits)
      auto num = misc::log2(e.size);
      auto den = misc::log2(e.hits);

      // Prevent underflow
      return std::min<size_t>(static_cast<size_t>(num > den ? num - den : 0),
                              NUM_BUCKETS - 1);
    }
    static constexpr bool elements_change_buckets = true;
  };

  // Select the element type for this type of caching strategy
  using strategy_type = std::conditional_t<
      CacheStrategy == CachingStrategy::LRU, LRUStrategy,
      std::conditional_t<CacheStrategy == CachingStrategy::SizeAwareLRU,
                         SizeAwareLRUStrategy,
                         SizeAndPopularityAwareLRUStrategy>>;

  using bucket_element_type = typename strategy_type::Element;

  // A std::list, ugh.
  // A list isn't so bad here. We will never traverse the list. We will only
  // access elements directly. It gives us stable iterators, and fast
  // insertion/deletion. We still have a lot of allocations/deallocations when
  // creating/deleting elements.
  //
  // Elements at the front of the list have been there the longest.
  using bucket_type = std::list<bucket_element_type>;

  using buckets_array_type =
      std::array<bucket_type, strategy_type::NUM_BUCKETS>;

  // Each bucket is an LRU for elements of a size range.
  buckets_array_type m_buckets;

  // A struct to help us find elements in buckets.
  struct ElementLocator {
    // The bucket index
    // NOTE: We use bucket indexes (instead of iterators) incase the cache is
    // moved (iterators would be invalidated).
    typename buckets_array_type::size_type bucket_ind;

    // Iterator into the bucket
    typename bucket_type::iterator bucket_it;
  };

  // Using std::map for its stable iterators.
  using map_type = std::map<Key, ElementLocator, Compare>;

  // Our map of keys to bucket elements.
  map_type m_keys_to_locators;

  // Object supplied by the client to compute the size of cache entries
  SizeCalculatorType m_size_calculator;

  // The current size of the cache (i.e. the sum of sizes for each element, as
  // given by the client)
  cache_size_type m_waterlevel{};

  // The "max" size of the cache. If the size ever exceeds this, the cache will
  // be drained to below the low_watermark
  //
  // NOTE: An exception to this rule is if you attempt to add an element bigger
  // than the max size. That element will live in the cache (all others will be
  // evicted).
  cache_size_type m_high_watermark;
  cache_size_type m_low_watermark;

  /// @brief The implementation behind fetch()
  /// @param k The key to look up
  /// @return A pointer to the cached value, or nullptr if the key is absent
  Value* pro_fetch(const Key& k) {
    if (const auto& map_it = m_keys_to_locators.find(k);
        map_it != std::end(m_keys_to_locators)) {
      // We found it!

      auto& [key, value] = *map_it;
      auto& bucket = m_buckets[value.bucket_ind];
      auto bucket_it = value.bucket_it;
      bucket_it->touch();

      if constexpr (strategy_type::elements_change_buckets) {
        // We must figure out its new bucket, and move it to the back of it.

        const auto new_bucket_ind = strategy_type::get_bucket_ind(*bucket_it);
        value.bucket_ind = new_bucket_ind;
        auto& new_bucket = m_buckets[new_bucket_ind];
        new_bucket.splice(std::end(new_bucket), bucket, bucket_it);
      } else {
        // Move it to the back of the bucket.
        bucket.splice(std::end(bucket), bucket, bucket_it);
      }

      return &bucket_it->value;
    } else {
      // We didn't find it.
      return nullptr;
    }
  }

  /// @brief Evicts entries until the cache is no bigger than @p watermark,
  /// or until it is empty
  /// @param watermark The size to drain down to
  void pro_evict(size_t watermark) {
    if constexpr (CacheStrategy == CachingStrategy::LRU) {
      // We don't need to rank any scores with a normal LRU cache
      while (m_waterlevel > watermark && !m_buckets[0].empty()) {
        auto& bucket = m_buckets[0];
        auto& element = bucket.front();
        m_waterlevel -= element.size;
        m_keys_to_locators.erase(element.map_it);
        bucket.pop_front();
      }
    } else if constexpr (CacheStrategy == CachingStrategy::SizeAwareLRU ||
                         CacheStrategy ==
                             CachingStrategy::SizeAndPopularityAwareLRU) {
      const auto& now = ClockType::now();

      struct Score {
        // Which bucket has this score
        typename buckets_array_type::iterator bucket_it;

        // The score.
        //
        // It's a duration - that doesn't make a ton of sense. But if you
        // consider the units, in the score calculation, it works.
        typename ClockType::duration score;

        // Less-than - for the max-heap we'll create. The highest scoring
        // bucket is the one we want to evict from first.
        bool operator<(const Score& rhs) const { return score < rhs.score; }
      };

      // Our scoring function.
      const auto& score_func = [&](auto bucket_it, const auto& element) {
        // <Time in the cache> * <group-size that the bucket holds>
        return (now - element.last_access_time) *
               (size_t{1} << std::distance(std::begin(m_buckets), bucket_it));
      };

      // Reserve up front: this is the only step here that can throw, and it
      // must not happen once evicting has started.
      std::vector<Score> scores;
      scores.reserve(strategy_type::NUM_BUCKETS);

      for (auto bucket_it = std::begin(m_buckets);
           bucket_it != std::end(m_buckets); ++bucket_it) {
        if (!bucket_it->empty()) {
          const auto& element = bucket_it->front();
          scores.push_back({bucket_it, score_func(bucket_it, element)});
        }
      }

      std::make_heap(std::begin(scores), std::end(scores));

      while (m_waterlevel > watermark && !scores.empty()) {
        // Move the highest scoring bucket out of the heap and onto the back
        // of the vector. Without this pop_heap, back() is just whatever
        // happens to be last in the heap's array -- only the *front* of a
        // heap is the maximum.
        std::pop_heap(std::begin(scores), std::end(scores));

        auto& score = scores.back();
        auto& bucket = *score.bucket_it;
        auto& element = bucket.front();
        m_waterlevel -= element.size;
        m_keys_to_locators.erase(element.map_it);
        bucket.pop_front();

        if (!bucket.empty()) {
          // Update the score for this element, and push it back into the heap -
          // to be re-ordered.
          const auto& next_element = bucket.front();
          score.score = score_func(score.bucket_it, next_element);
          std::push_heap(std::begin(scores), std::end(scores));
        } else {
          // This bucket is empty now, its score doesn't matter anymore.
          scores.pop_back();
        }
      }
    } else {
      static_assert(misc::always_false_v<Key>, "Missing cache strategy.");
    }
  }

 public:
  /// @brief Constructs an empty cache
  /// @param high_watermark The size the cache may not exceed. Going over it
  /// drains the cache down below @p low_watermark.
  /// @param low_watermark The size the cache is drained back down to
  /// @param sc The object that reports the size of a cached value
  LRUCache(cache_size_type high_watermark, cache_size_type low_watermark,
           SizeCalculatorType sc = SizeCalculatorType())
      : m_size_calculator(std::move(sc)),
        m_high_watermark(high_watermark),
        m_low_watermark(low_watermark) {}

  /// @brief Not copyable. The cache holds iterators into its own
  /// containers, which a copy would leave pointing at the original.
  LRUCache(const LRUCache&) = delete;

  /// @copydoc LRUCache(const LRUCache&)
  LRUCache& operator=(const LRUCache&) = delete;

  /// @brief Takes over the contents of another cache
  /// @note The moved-from cache is not left in a consistent state. Call
  /// clear() on it before using it again.
  LRUCache(LRUCache&&) = default;

  /// @copydoc LRUCache(LRUCache&&)
  LRUCache& operator=(LRUCache&&) = default;

  /// @brief Looks up a key, marking the entry as recently used
  /// @param k The key to look up
  /// @return A pointer to the cached value, or nullptr if the key is absent
  /// @note Although this hands back a non-const pointer, the value's size
  /// is not recalculated. Take care not to alter its size.
  Value* fetch(const Key& k) { return pro_fetch(k); }

  /// @brief Looks up a key, marking the entry as recently used
  /// @param k The key to look up
  /// @return A reference to the cached value
  /// @throws std::out_of_range if the key is absent
  /// @note Although this hands back a non-const reference, the value's size
  /// is not recalculated. Take care not to alter its size.
  Value& at(const Key& k) {
    Value* v = fetch(k);
    if (v) return *v;
    throw std::out_of_range("Key not found in cache");
  }

  /// @brief Inserts a key/value pair, evicting entries if that would take
  /// the cache over its high watermark
  /// @param kv The key and value to insert
  /// @return A reference to the cached value and whether it was the one
  /// just inserted. An existing entry is left untouched and is not marked
  /// as recently used.
  /// @note Inserting an element larger than the high watermark evicts
  /// everything else and keeps it anyway.
  /// @note If the size calculator or an allocation throws, the new entry is
  /// not added, though entries evicted to make room for it stay evicted.
  std::pair<Value&, bool> insert(value_type&& kv) {
    auto& [key, value] = kv;

    // Look the key up without adding it yet: the map must never hold an
    // entry whose locator doesn't point at a real element.
    auto hint = m_keys_to_locators.lower_bound(key);
    if (hint != std::end(m_keys_to_locators) &&
        !m_keys_to_locators.key_comp()(key, hint->first)) {
      return {hint->second.bucket_it->value, false};
    }

    const auto size = m_size_calculator(value);

    if (m_waterlevel + size > m_high_watermark) {
      // Make room for this element.

      // Prevent underflow
      const auto size_to_request =
          size > m_low_watermark ? 0 : m_low_watermark - size;

      pro_evict(size_to_request);
      // Eviction erased map entries, which may have included the hint.
      hint = m_keys_to_locators.lower_bound(key);
    }

    const auto map_it = m_keys_to_locators.emplace_hint(hint, std::move(key),
                                                        ElementLocator{});
    try {
      bucket_element_type be(std::move(value), size, map_it);

      const auto bucket_ind = strategy_type::get_bucket_ind(be);
      auto& bucket = m_buckets[bucket_ind];

      const auto element_it = bucket.emplace(std::end(bucket), std::move(be));

      map_it->second = {bucket_ind, element_it};
      m_waterlevel += size;

      return {element_it->value, true};
    } catch (...) {
      m_keys_to_locators.erase(map_it);
      throw;
    }
  }

  /// @copydoc insert(value_type&&)
  std::pair<Value&, bool> insert(const value_type& kv) {
    return insert(value_type{kv});
  }

  /// @brief Removes the entry with the given key, if there is one
  /// @param k The key to remove
  /// @return 1 if an entry was removed, 0 if the key was absent
  size_t erase(const Key& k) {
    if (const auto& map_it = m_keys_to_locators.find(k);
        map_it == std::end(m_keys_to_locators)) {
      return 0;
    } else {
      const auto& [key, value] = *map_it;

      auto& bucket = m_buckets[value.bucket_ind];
      auto bucket_it = value.bucket_it;
      m_waterlevel -= bucket_it->size;
      bucket.erase(bucket_it);
      m_keys_to_locators.erase(map_it);

      return 1;
    }
  }

  /// @brief Returns the summed size of everything cached, as reported by
  /// the size calculator
  /// @return The current waterlevel
  [[nodiscard]] cache_size_type cache_size() const { return m_waterlevel; }

  /// @brief Removes every entry and resets the waterlevel to zero
  void clear() {
    for (auto&& bucket : m_buckets) {
      bucket.clear();
    }

    m_keys_to_locators.clear();
    m_waterlevel = {};
  }

  /// @brief Returns the number of cached entries
  /// @return The entry count
  /// @note This is a count of entries, not their summed size. For that,
  /// see cache_size().
  [[nodiscard]] size_t size() const {
    assert(std::size(m_keys_to_locators) ==
           (std::accumulate(
               std::begin(m_buckets), std::end(m_buckets), size_t{0},
               [](size_t i, const auto& l) { return i + std::size(l); })));
    return std::size(m_keys_to_locators);
  }
};

}  // namespace misc
