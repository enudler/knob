#pragma once

#include <deque>
#include <string>
#include <utility>

namespace knob {

// FIFO where a job with a non-empty `key` replaces the queued job with the same
// key (so a fast knob spin sends only the latest level). The replacement goes to
// the back, so a refresh always runs after the actions posted before it.
// Not thread-safe: the owner locks around it.
template <typename Job>
class JobQueue {
 public:
  void push(Job job) {
    if (!job.key.empty()) {
      for (auto it = jobs_.begin(); it != jobs_.end(); ++it) {
        if (it->key == job.key) {
          jobs_.erase(it);
          break;
        }
      }
    }
    jobs_.push_back(std::move(job));
  }

  bool pop(Job* out) {
    if (jobs_.empty()) return false;
    *out = std::move(jobs_.front());
    jobs_.pop_front();
    return true;
  }

  bool has_other_than(const std::string& key) const {
    for (const auto& j : jobs_) {
      if (j.key != key) return true;
    }
    return false;
  }

  size_t size() const { return jobs_.size(); }

 private:
  std::deque<Job> jobs_;
};

}  // namespace knob
