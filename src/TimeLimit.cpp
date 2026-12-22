#include "TimeLimit.h"

#include <algorithm>
#include <chrono>

using manifold::Manifold;

double g_stepSeconds = 30;

TimeLimit::TimeLimit(double seconds) {
    if (seconds <= 0) return;
    m_clock = std::thread([this, seconds] {
        std::unique_lock<std::mutex> hold(m_lock);
        if (!m_wake.wait_for(hold, std::chrono::duration<double>(seconds), [this] { return m_done; })) m_work.Cancel();
    });
}

TimeLimit::~TimeLimit() {
    {
        std::lock_guard<std::mutex> hold(m_lock);
        m_done = true;
    }
    m_wake.notify_all();
    if (m_clock.joinable()) m_clock.join();
}

Manifold TimeLimit::settle(const Manifold& m) const {
    if (over()) return {};
    Manifold out = m.WithContext(m_work);
    return out.Status() == Manifold::Error::Cancelled ? Manifold() : out;
}

static std::vector<std::vector<double>> s_slow;
static std::mutex s_slowLock;

bool ranOutOfTime(const std::vector<double>& key) {
    std::lock_guard<std::mutex> hold(s_slowLock);
    return std::find(s_slow.begin(), s_slow.end(), key) != s_slow.end();
}

void rememberSlow(const std::vector<double>& key) {
    std::lock_guard<std::mutex> hold(s_slowLock);
    s_slow.push_back(key);
    if (s_slow.size() > 40) s_slow.erase(s_slow.begin());
}

std::vector<double> partKey(const Manifold& part) {
    manifold::Box b = part.BoundingBox();
    return {(double)part.NumVert(), (double)part.NumTri(), part.Volume(), part.SurfaceArea(), b.min.x, b.min.y, b.min.z, b.max.x, b.max.y, b.max.z};
}
