#include "BuildCache.h"

#include "Modeler.h"

#include <algorithm>
#include <atomic>
#include <exception>
#include <mutex>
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
    // (an error, such as no memory left, is handed to whoever asked for the work; left in a thread it would end the program)
    std::exception_ptr trouble;
    std::mutex lock;
    auto run = [&] {
        try {
            for (size_t k; (k = next++) < count;) work(k);
        } catch (...) {
            std::lock_guard<std::mutex> hold(lock);
            if (!trouble) trouble = std::current_exception();
            next = count;
        }
    };
    std::vector<std::thread> threads;
    for (size_t i = 1; i < workers; i++) threads.emplace_back(run);
    run();
    for (std::thread& t : threads) t.join();
    if (trouble) std::rethrow_exception(trouble);
}

void settleAll(const std::vector<BodySolid*>& solids) {
    std::vector<BodySolid*> todo;  // (one for each mark: two threads mustn't write to the same one)
    for (BodySolid* s : solids)
        if (!s->mark->done && std::none_of(todo.begin(), todo.end(), [&](const BodySolid* t) { return t->mark == s->mark; })) todo.push_back(s);
    sideBySide(todo.size(), [&](size_t k) { todo[k]->settle(); });
    for (BodySolid* s : solids) s->settle();
}

void BodySolid::settle() {
    if (!mark->done) {
        if (mark->plan && mark->plan->worthIt()) m = mark->plan->work();
        m.IsEmpty();
        mark->done = m;
        mark->plan.reset();
    }
    m = *mark->done;
}

bool SolidPlan::worthIt() const {
    if (adds.size() + cuts.size() < 3) return false;
    size_t triangles = 0;
    for (const auto* list : {&adds, &cuts})
        for (const BodySolid& b : *list) triangles += b.m.NumTri();
    return triangles > 4000;
}

// Solids `first` to `end` of the list in one, kept for the next build. `deep`: how often it has been split up over threads.
static Manifold group(const std::vector<BodySolid>& list, size_t first, size_t end, const std::shared_ptr<SolidStore>& store, int deep) {
    if (first == end) return {};
    if (end - first == 1) return list[first];
    SolidKey key("group");
    for (size_t k = first; k < end; k++) key.add(list[k]);
    {
        std::lock_guard<std::mutex> hold(store->lock);
        if (auto it = store->marks.find(key.text()); it != store->marks.end()) {
            it->second->used = store->build;
            return *it->second->done;
        }
    }
    const size_t middle = first + (end - first) / 2;
    Manifold half[2];
    auto work = [&](size_t k) { half[k] = group(list, k ? middle : first, k ? end : middle, store, deep + 1); };
    if (deep < 3) sideBySide(2, work);
    else { work(0); work(1); }
    Manifold all = half[0] + half[1];
    all.IsEmpty();
    auto mark = BodySolid::fresh();
    mark->done = all;
    std::lock_guard<std::mutex> hold(store->lock);
    mark->used = store->build;
    store->marks.insert_or_assign(key.text(), mark);
    return all;
}

Manifold SolidPlan::work() const {
    const std::shared_ptr<SolidStore> there = store.lock();
    const std::shared_ptr<SolidStore> kept = there ? there : std::make_shared<SolidStore>();
    BodySolid on = base;
    on.settle();
    // The first one apart: while a step is being changed it is that one, and the ones after it stay as they are.
    Manifold more, less;
    sideBySide(2, [&](size_t k) { (k ? less : more) = k ? group(cuts, std::min<size_t>(1, cuts.size()), cuts.size(), kept, 1) : group(adds, std::min<size_t>(1, adds.size()), adds.size(), kept, 1); });
    std::vector<Manifold> all = {on.m, more};
    if (!adds.empty()) all.push_back(adds[0]);
    const Manifold whole = Manifold::BatchBoolean(all, manifold::OpType::Add);
    return cuts.empty() ? whole : whole - (cuts[0].m + less);
}

BodySolid BuildCache::make(const SolidKey& key, Manifold lazy, const std::vector<const BodySolid*>& from, const SolidPlan* plan) {
    std::lock_guard<std::mutex> hold(m_store->lock);
    std::shared_ptr<SolidMark>& mark = m_store->marks[key.text()];
    if (!mark) {
        mark = BodySolid::fresh();
        for (const BodySolid* b : from) mark->from.push_back(b->mark);
        if (plan) {
            auto how = std::make_shared<SolidPlan>(*plan);
            how->store = m_store;
            mark->plan = how;
        }
    }
    mark->used = m_store->build;
    return {mark->done ? *mark->done : std::move(lazy), mark};
}

std::vector<BodySolid> BuildCache::tools(const SolidKey& key, size_t count, const std::vector<const BodySolid*>& from,
                                         const std::function<std::vector<Manifold>()>& work, std::shared_ptr<const void> keep) {
    std::vector<BodySolid> out;
    {
        std::lock_guard<std::mutex> hold(m_store->lock);
        for (size_t k = 0; k < count; k++) {
            auto it = m_store->marks.find(SolidKey(key).add(k).text());
            if (it == m_store->marks.end() || !it->second->done) break;
            it->second->used = m_store->build;
            out.push_back({*it->second->done, it->second});
        }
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
        std::lock_guard<std::mutex> hold(m_store->lock);
        mark.used = m_store->build;
        m_store->marks[SolidKey(key).add(k).text()] = out[k].mark;
    }
    return out;
}

void BuildCache::tidy(size_t triangles) {
    // (use_count: someone else has it, so letting go of it here would only make the next build do it again)
    struct Spare { uint64_t used; size_t weight; const std::string* key; };
    std::vector<Spare> spare;
    size_t total = 0;
    std::lock_guard<std::mutex> hold(m_store->lock);
    for (const auto& [key, mark] : m_store->marks) {
        if (mark.use_count() > 1) continue;
        const size_t weight = 20 + (mark->done ? mark->done->NumTri() : 0) + (mark->shown ? mark->shown->tris.size() / 2 : 0);
        spare.push_back({mark->used, weight, &key});
        total += weight;
    }
    std::sort(spare.begin(), spare.end(), [](const Spare& a, const Spare& b) { return a.used < b.used; });
    for (const Spare& s : spare) {
        if (total <= triangles) break;
        total -= s.weight;
        m_store->marks.erase(m_store->marks.find(*s.key));
    }
}
