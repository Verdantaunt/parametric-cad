// The solids (see Printing.h). What the print check finds is in PrintCheck.cpp.

#include "Printing.h"
#include "Shell.h"

#include <manifold/cross_section.h>

#include <algorithm>
#include <cmath>

using manifold::CrossSection;
using manifold::Manifold;
using manifold::SimplePolygon;
using manifold::vec2;
using manifold::vec3;

namespace print {

Manifold bore(double r, double height, int roof, vec2 up, int segs) {
    if (!roof) return Manifold::Cylinder(height, r, r, segs);
    const double turn = std::atan2(up.y, up.x);
    SimplePolygon p;
    for (int k = 0; k <= segs * 3 / 4; k++) {  // from 45 degrees past the top, all the way round to 45 degrees before it
        const double a = turn + (45 + 270.0 * k / (segs * 3 / 4)) * DEG2RAD;
        p.push_back({r * std::cos(a), r * std::sin(a)});
    }
    const vec2 side(-up.y, up.x);
    if (roof == 1) p.push_back(up * (r * std::sqrt(2.0)));
    else for (double s : {-1.0, 1.0}) p.push_back(up * r + side * (s * r * (std::sqrt(2.0) - 1)));  // the 45 degree lines, up to the height of the hole
    return Manifold::Extrude({p}, height);
}

Manifold nutPocket(double flats, double height, vec2 up) {
    const double r = flats / 2 / std::cos(30 * DEG2RAD), turn = std::atan2(up.y, up.x) + 30 * DEG2RAD;
    SimplePolygon p;
    for (int k = 0; k < 6; k++) p.push_back({r * std::cos(turn + k * 60 * DEG2RAD), r * std::sin(turn + k * 60 * DEG2RAD)});
    return Manifold::Extrude({p}, height);
}

// Where pegs can go in the cut: inside `room` (what is left of the cut face after taking the walls off), far apart.
static std::vector<vec2> pegPlaces(const CrossSection& room, int count, double apart) {
    const manifold::Rect box = room.Bounds();
    const vec2 size = box.max - box.min;
    std::vector<vec2> all;
    for (const SimplePolygon& loop : room.ToPolygons())
        for (size_t i = 0; i < loop.size(); i++) {
            const vec2 a = loop[i], b = loop[(i + 1) % loop.size()];
            const int n = std::max(1, (int)std::ceil(linalg::length(b - a) / std::max(0.5, linalg::length(size) / 60)));
            for (int k = 0; k < n; k++) all.push_back(a + (b - a) * ((double)k / n));
        }
    if (all.empty()) return {};
    const vec2 middle = (box.min + box.max) * 0.5;
    if (count == 1) {  // as deep inside as it can be
        CrossSection last = room;
        for (double off = std::max(size.x, size.y) / 2; off > 0.01; off /= 2)
            for (CrossSection in = last.Offset(-off, CrossSection::JoinType::Round, 2, 32); !in.IsEmpty(); in = last.Offset(-off, CrossSection::JoinType::Round, 2, 32)) last = in;
        vec2 best = all[0];
        double near = 1e300;
        for (const SimplePolygon& loop : last.ToPolygons())
            for (vec2 p : loop) if (const double d = linalg::length(p - middle); d < near) { near = d; best = p; }
        return {best};
    }
    // The first one at an end, and each next one where the closest peg is furthest away
    std::vector<vec2> out;
    auto away = [&](vec2 p) {
        double d = 1e300;
        for (vec2 o : out) d = std::min(d, linalg::length(p - o));
        return d;
    };
    const auto first = std::max_element(all.begin(), all.end(), [&](vec2 a, vec2 b) {
        const double da = linalg::length(a - middle), db = linalg::length(b - middle);
        if (std::fabs(da - db) > 1e-6) return da < db;
        return a.x != b.x ? a.x > b.x : a.y > b.y;  // corners just as far away: always the same one
    });
    out.push_back(*first);
    while ((int)out.size() < count) {
        vec2 next = all[0];
        double best = -1;
        for (vec2 p : all) if (const double d = away(p); d > best + 1e-6) { best = d; next = p; }
        if (best < apart) break;
        out.push_back(next);
    }
    return out;
}

Pegged pegs(const Manifold& keep, const Manifold& other, vec3 n, double at, const PegSizes& size) {
    Pegged out;
    out.keep = keep;
    out.other = other;
    const double r = size.d / 2, room = size.room;
    if (size.d < 1) { out.error = "Pegs must be at least 1 mm wide"; return out; }
    if (size.deep < 1) { out.error = "Pegs must go at least 1 mm into each half"; return out; }
    if (room < 0 || room > r) { out.error = "The room round the pegs must be from 0 to " + std::string(TextFormat("%g", r)) + " mm"; return out; }
    // Seen along the cut: x and y in it, z up into the half that stays. y goes as straight up as it can.
    vec3 y = std::fabs(n.y) < 0.9 ? vec3(0, 1, 0) : vec3(0, 0, -1);
    const vec3 x = linalg::normalize(linalg::cross(y, n));
    y = linalg::cross(n, x);
    const manifold::mat3x4 place(x, y, n, n * at);
    const manifold::mat3x4 back = manifold::mat3x4(vec3(x.x, y.x, n.x), vec3(x.y, y.y, n.y), vec3(x.z, y.z, n.z), vec3(0, 0, -at));
    const Manifold up = keep.Transform(back), down = other.Transform(back);
    const double hole = size.deep + 0.5;  // a little deeper than the peg, or a drop of glue holds the halves apart
    // Where there is material all the way along a hole this wide with a wall round it
    std::vector<CrossSection> cuts;
    auto slices = [&](const Manifold& half, double way) {
        for (double z : {0.02, hole * 0.25, hole * 0.5, hole * 0.75, hole, hole + 0.8}) cuts.push_back(CrossSection(half.Slice(way * z)));
    };
    slices(up, 1);
    slices(down, -1);
    const CrossSection solid = CrossSection::BatchBoolean(cuts, manifold::OpType::Intersect);
    auto left = [&](double radius) { return solid.Offset(-radius, CrossSection::JoinType::Round, 2, 32); };
    std::vector<vec2> spots;
    for (double wall : {std::max(2.4, size.d * 0.8), std::max(1.6, size.d * 0.4), 1.2}) {
        const std::vector<vec2> now = pegPlaces(left(r + room + wall), size.count, size.d + 2 * room + 2);
        if (now.size() > spots.size()) spots = now;
        if ((int)spots.size() >= size.count) break;
    }
    if (spots.empty()) {
        double lo = 0, hi = r;  // the widest that does fit
        for (int k = 0; k < 9; k++) (left((lo + hi) / 2 + room + 1.2).IsEmpty() ? hi : lo) = (lo + hi) / 2;
        out.error = 2 * lo >= 1.5 ? "No room for pegs this size here. Pegs of " + std::string(TextFormat("%g", std::floor(4 * lo) / 2)) + " mm fit, or try shorter ones"
                                  : "The part is too thin where it is cut for pegs. Move the cut, or make the pegs shorter";
        return out;
    }
    out.placed = (int)spots.size();
    const int segs = 48;
    std::vector<Manifold> holes, sticks;
    const double tip = std::min(0.6, r / 3);
    // A peg from z = 0 up, with its end bevelled so it finds the hole
    const Manifold half = Manifold::Cylinder(size.deep - tip, r, r, segs) + Manifold::Cylinder(tip, r, r - tip, segs).Translate({0, 0, size.deep - tip});
    for (vec2 s : spots) {
        const vec3 to(s.x, s.y, 0);
        const double low = size.kind == 2 ? 0 : hole;
        holes.push_back(Manifold::Cylinder(hole + low, r + room, r + room, segs).Translate(to + vec3(0, 0, -low)));
        if (size.kind == 1) {  // loose: with a flat side, to print it lying down on
            Manifold peg = half + half.Mirror({0, 0, 1});
            sticks.push_back(peg.TrimByPlane({0, 1, 0}, -r * 0.8).Translate(to));
        } else if (size.kind == 2)
            sticks.push_back((half + Manifold::Cylinder(0.5, r, r, segs).Translate({0, 0, -0.5})).Translate(to));
    }
    const Manifold drill = Manifold::BatchBoolean(holes, manifold::OpType::Add);
    out.keep = keep - drill.Transform(place);
    const Manifold stick = sticks.empty() ? Manifold() : Manifold::BatchBoolean(sticks, manifold::OpType::Add).Transform(place);
    if (size.kind == 2) out.other = other + stick;
    else out.other = other - drill.Transform(place);
    if (size.kind == 1) out.pegs = stick;
    return out;
}

Manifold grown(const Manifold& part, const manifold::Box& box, double room, const TimeLimit& limit) {
    const vec3 more(2 * room + 0.5);
    Manifold near = part;
    if (const manifold::Box all = part.BoundingBox(); linalg::any(linalg::less(all.min, box.min - more)) || linalg::any(linalg::greater(all.max, box.max + more)))
        near = part ^ Manifold::Cube(box.max - box.min + 2.0 * more).Translate(box.min - more);
    if (near.IsEmpty() || room <= 0) return near;
    return growPart(near, room, near.NumTri() < 400 ? 24 : 16, limit);
}

}  // namespace print
