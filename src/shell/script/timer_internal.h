#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>

namespace mb_shell::detail {

struct timer_item {
    int id = 0;
    int64_t deadline_ms = 0;
    int64_t delay_ms = 0;
    uint64_t generation = 0;
    bool repeat = false;
    bool queued = false;
};

class timer_schedule {
  public:
    int add(int64_t now_ms, int64_t delay_ms, bool repeat,
            uint64_t generation = 0) {
        const int64_t period = std::max<int64_t>(delay_ms, repeat ? 1 : 0);
        const int id = ++next_id_;
        entries_.emplace(
            id, timer_item{id, now_ms + period, period, generation, repeat, false});
        return id;
    }

    bool cancel(int id) { return entries_.erase(id) > 0; }

    size_t invalidate_generation(uint64_t generation) {
        return std::erase_if(entries_, [generation](const auto &kv) {
            return kv.second.generation == generation;
        });
    }

    template <typename Pred> size_t prune_if(Pred &&pred) {
        return std::erase_if(entries_, [&pred](const auto &kv) {
            return pred(kv.first, kv.second);
        });
    }

    bool contains(int id) const { return entries_.contains(id); }
    bool empty() const { return entries_.empty(); }

    std::optional<int64_t> next_deadline_ms() const {
        std::optional<int64_t> best;
        for (const auto &[id, item] : entries_) {
            if (!item.queued && (!best || item.deadline_ms < *best))
                best = item.deadline_ms;
        }
        return best;
    }

    std::optional<timer_item> pop_due(int64_t now_ms) {
        auto best = entries_.end();
        for (auto it = entries_.begin(); it != entries_.end(); ++it) {
            if (it->second.queued)
                continue;
            if (best == entries_.end() ||
                it->second.deadline_ms < best->second.deadline_ms) {
                best = it;
            }
        }
        if (best == entries_.end() || best->second.deadline_ms > now_ms)
            return std::nullopt;
        best->second.queued = true;
        return best->second;
    }

    bool finish_dispatch(int id, int64_t now_ms) {
        auto it = entries_.find(id);
        if (it == entries_.end())
            return false;
        if (!it->second.repeat) {
            entries_.erase(it);
            return false;
        }
        it->second.deadline_ms = now_ms + it->second.delay_ms;
        it->second.queued = false;
        return true;
    }

  private:
    std::map<int, timer_item> entries_;
    int next_id_ = 0;
};

} // namespace mb_shell::detail
