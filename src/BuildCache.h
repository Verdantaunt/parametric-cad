#pragma once
// What was worked out in the last few builds, so that a change in one place doesn't work out the rest of the design again.
//
// Every solid that a build makes has a mark for what went into it: "this extrude of this sketch", "body 7 with that solid cut
// out of it". When the next build comes to a solid with the same mark, it takes the one that is there. Changing one part
// of an engine then makes that part anew, and the others are the same solids as before, down to the numbers that
// FaceRefs.h knows their faces by.
//
// RULE for a new step in buildModel: give a body what the step makes of it as a plain Manifold and it gets a mark of its own.
// That is always right, only not as quick. BuildCache::make and BuildCache::tools are for the quick way: their key must hold everything that
// decides how the result comes out.

#include "Skin.h"

#include <manifold/manifold.h>

#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

struct BuildResult;
struct SolidPlan;

struct SolidMark {
    uint64_t                                 number = 0;  // no two marks in a run of the program have the same
    std::vector<std::shared_ptr<SolidMark>>  from;        // what it was made of: kept as long as this is
    std::optional<manifold::Manifold>        done;        // the solid, once it is worked out
    std::shared_ptr<const BuildResult>       shown;       // its triangles and edges for the screen, once they were asked for
    std::shared_ptr<const std::vector<int>>  faces;       // the face that each of those triangles is on (BuildResult::triFace), once that was asked for
    std::shared_ptr<const SolidPlan>         plan;        // until it is worked out: how
    std::shared_ptr<const void>              keep;        // big data that the key only points at
    std::shared_ptr<const Skins>             skins;       // the smooth surfaces behind its triangles, for saving (Skin.h)
    uint64_t                                 used = 0;    // the last build that asked for it
};

// A solid and its mark.
struct BodySolid {
    manifold::Manifold         m;
    std::shared_ptr<SolidMark> mark;

    BodySolid() : mark(nothing()) {}
    BodySolid(manifold::Manifold solid) : m(std::move(solid)), mark(fresh()) {}
    BodySolid(manifold::Manifold solid, std::shared_ptr<SolidMark> of) : m(std::move(solid)), mark(std::move(of)) {}
    operator const manifold::Manifold&() const { return m; }

    // Work it out now, or take what is there. Manifold puts work off, and does what was put off in one go.
    void settle();
    bool empty() { settle(); return m.IsEmpty(); }

    static std::shared_ptr<SolidMark> fresh();
    static std::shared_ptr<SolidMark> nothing();  // of a body with nothing in it yet
};

// Works all of these out, several at a time.
void settleAll(const std::vector<BodySolid*>& solids);
// work(0) ... work(count - 1), several at a time.
void sideBySide(size_t count, const std::function<void(size_t)>& work);

// What decides how a solid comes out, in a row.
class SolidKey {
public:
    explicit SolidKey(const char* what) : m_text(what) {}
    template <class T> SolidKey& add(const T& v) {
        static_assert(std::is_arithmetic_v<T> || std::is_enum_v<T>, "numbers one by one: a struct can have gaps between them");
        m_text.append(reinterpret_cast<const char*>(&v), sizeof v);
        return *this;
    }
    SolidKey& add(const std::string& s) { add(s.size()); m_text += s; return *this; }
    SolidKey& add(const BodySolid& b) { return add(b.mark->number); }
    SolidKey& add(const manifold::vec3& v) { return add(v.x).add(v.y).add(v.z); }
    SolidKey& add(const manifold::mat3x4& m) { for (int k = 0; k < 4; k++) add(m[k]); return *this; }
    const std::string& text() const { return m_text; }
private:
    std::string m_text;
};

// The marks of a cache. Copies of a cache share it: what a mark says is so everywhere.
struct SolidStore {
    std::mutex lock;
    std::unordered_map<std::string, std::shared_ptr<SolidMark>> marks;
    uint64_t build = 0;
};

// A body that is a solid with steps in a row added to it and cut out of it. On a detailed body those are put together in groups
// that are kept: when one of the steps changes, only the groups with that one in it are made again.
struct SolidPlan {
    BodySolid                 base;
    std::vector<BodySolid>    adds, cuts;
    std::weak_ptr<SolidStore> store;

    bool               worthIt() const;  // small ones are quicker in one go
    manifold::Manifold work() const;
};

class BuildCache {
public:
    // A body after a step: `lazy` is what it is made of. If the same was done before, it is that one.
    BodySolid make(const SolidKey& key, manifold::Manifold lazy, const std::vector<const BodySolid*>& from, const SolidPlan* plan = nullptr);
    // `count` solids that a step works with, worked out. `work` makes them if they aren't there; when it returns fewer
    // (something is wrong), nothing is kept and that is what comes back.
    std::vector<BodySolid> tools(const SolidKey& key, size_t count, const std::vector<const BodySolid*>& from,
                                 const std::function<std::vector<manifold::Manifold>()>& work, std::shared_ptr<const void> keep = nullptr);
    void nextBuild() { m_store->build++; }
    // Lets go of what no build in memory uses, the oldest first, down to a number of triangles.
    void tidy(size_t triangles = 600000);
    void clear() { m_store = std::make_shared<SolidStore>(); }

private:
    std::shared_ptr<SolidStore> m_store = std::make_shared<SolidStore>();
};
