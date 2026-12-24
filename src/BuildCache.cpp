#include "BuildCache.h"

#include "Modeler.h"

#include <algorithm>
#include <atomic>
#include <thread>

using manifold::Manifold;

std::shared_ptr<SolidMark> BodySolid::fresh() {
    static std::atomic<uint64_t> last{0};
    auto mark = std::make_shared<SolidMark>();
    mark->number = ++last;
    return mark;
}

std::shared_ptr<SolidMark> BodySolid::nothing() {
    static const std::shared_ptr<SolidMark> none = [] {
        auto mark = std::make_shared<SolidMark>();
        mark->done = Manifold();
        return mark;
    }();
    return none;
}

void sideBySide(size_t count, const std::function<void(size_t)>& work) {
    const size_t workers = std::min<size_t>({count, std::max(1u, std::thread::hardware_concurrency()), 16});
    std::atomic<size_t> next{0};
    auto run = [&] { for (size_t k; (k = next++) < count;) work(k); };
    std::vector<std::thread> threads;
    for (size_t i = 1; i < workers; i++) threads.emplace_back(run);
    run();
    for (std::thread& t : threads) t.join();
}

void settleAll(const std::vector<BodySolid*>& solids) {
    std::vector<BodySolid*> todo;  // (one for each mark: two threads mustn't write to the same one)
    for (BodySolid* s : solids)
        if (!s->mark->done && std::none_of(todo.begin(), todo.end(), [&](const BodySolid* t) { return t->mark == s->mark; })) todo.push_back(s);
    sideBySide(todo.size(), [&](size_t k) { todo[k]->settle(); });
    for (BodySolid* s : solids) s->settle();
}

BodySolid BuildCache::make(const SolidKey& key, Manifold lazy, const std::vector<const BodySolid*>& from) {
    std::shared_ptr<SolidMark>& mark = m_marks[key.text()];
    if (!mark) {
        mark = BodySolid::fresh();
        for (const BodySolid* b : from) mark->from.push_back(b->mark);
    }
    mark->used = m_build;
    return {mark->done ? *mark->done : std::move(lazy), mark};
}

std::vector<BodySolid> BuildCache::tools(const SolidKey& key, size_t count, const std::vector<const BodySolid*>& from,
                                         const std::function<std::vector<Manifold>()>& work, std::shared_ptr<const void> keep) {
    std::vector<BodySolid> out;
    for (size_t k = 0; k < count; k++) {
        auto it = m_marks.find(SolidKey(key).add(k).text());
        if (it == m_marks.end() || !it->second->done) break;
        it->second->used = m_build;
        out.push_back({*it->second->done, it->second});
    }
    if (out.size() == count) return out;
    out.clear();
    for (Manifold& m : work()) out.push_back(std::move(m));
    if (out.size() != count) return out;
    for (size_t k = 0; k < count; k++) {
        out[k].settle();
        SolidMark& mark = *out[k].mark;
        for (const BodySolid* b : from) mark.from.push_back(b->mark);
        mark.keep = keep;
        mark.used = m_build;
        m_marks[SolidKey(key).add(k).text()] = out[k].mark;
    }
    return out;
}

void BuildCache::tidy(size_t triangles) {
    // (use_count: someone else has it, so letting go of it here would only make the next build do it again)
    struct Spare { uint64_t used; size_t weight; const std::string* key; };
    std::vector<Spare> spare;
    size_t total = 0;
    for (const auto& [key, mark] : m_marks) {
        if (mark.use_count() > 1) continue;
        const size_t weight = 20 + (mark->done ? mark->done->NumTri() : 0) + (mark->shown ? mark->shown->tris.size() / 2 : 0);
        spare.push_back({mark->used, weight, &key});
        total += weight;
    }
    std::sort(spare.begin(), spare.end(), [](const Spare& a, const Spare& b) { return a.used < b.used; });
    for (const Spare& s : spare) {
        if (total <= triangles) break;
        total -= s.weight;
        m_marks.erase(m_marks.find(*s.key));
    }
}
