#pragma once
// A stop for steps that would keep the program frozen: 200 overlapping copies of a detailed part, or a shell of one,
// can take many minutes. Work that is given the limit's context is broken off when the time is up.
#include <manifold/manifold.h>

#include <condition_variable>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

constexpr double kStepSeconds = 30;  // the longest one step may take

class TimeLimit {
public:
    explicit TimeLimit(double seconds = kStepSeconds);
    ~TimeLimit();
    TimeLimit(const TimeLimit&) = delete;
    TimeLimit& operator=(const TimeLimit&) = delete;

    bool over() const { return m_work.Cancelled(); }
    // Do the work behind `m` now. What comes back is empty when the time ran out.
    manifold::Manifold settle(const manifold::Manifold& m) const;

private:
    manifold::ExecutionContext m_work;
    std::mutex                 m_lock;
    std::condition_variable    m_wake;
    bool                       m_done = false;
    std::thread                m_clock;
};

// Steps that ran out of time, so that the same one isn't tried again at every change after it.
// The key says what was asked: numbers that describe the part and the step.
bool ranOutOfTime(const std::vector<double>& key);
void rememberSlow(const std::vector<double>& key);
std::vector<double> partKey(const manifold::Manifold& part);  // size, detail and place of a part
