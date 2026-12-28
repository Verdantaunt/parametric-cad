#include "Motion.h"
#include "raymath.h"

#include <algorithm>
#include <cmath>

std::vector<const Feature*> movingJoints(const Document& doc, const BuildResult& r) {
    const StillAssembly still(doc, r);
    std::vector<const Feature*> out;
    for (int b : r.bodyIds)
        if (const Feature* j = placingJoint(doc, r, b); j && j->motion && std::find(out.begin(), out.end(), j) == out.end()) out.push_back(j);
    std::sort(out.begin(), out.end(), [&](const Feature* a, const Feature* b) { return doc.indexOf(a->id) < doc.indexOf(b->id); });
    return out;
}

int dofCount(const Feature& j) {
    static const int ways[kJointKinds] = {0, 1, 1, 1, 2, 2, 3, 3};
    return j.motion > 0 && j.motion < kJointKinds ? ways[j.motion] : 0;
}

bool dofTurns(const Feature& j, int way) { return way ? j.motion == 7 : j.motion != 2; }

const char* dofName(const Feature& j, int way) {
    if (j.motion == 7) return way == 0 ? "Turn" : way == 1 ? "Tilt X" : "Tilt Y";
    if (j.motion == 6 && way) return way == 1 ? "Slide X" : "Slide Y";
    return way || j.motion == 2 ? "Slide" : j.motion == 3 ? "Open" : "Turn";
}

const char* dofField(const Feature& j, int way) {
    if (way == 0) return j.motion == 2 ? "distance" : j.motion == 3 ? "hingeAngle" : "angle";
    if (j.motion == 4) return "distance";
    if (j.motion == 7) return way == 1 ? "tiltX" : "tiltY";
    return way == 1 ? "offX" : "offY";
}

float& dofRest(Feature& j, int way) {
    if (way == 0) return j.motion == 2 ? j.distance : j.motion == 3 ? j.hingeAngle : j.angle;
    if (j.motion == 4) return j.distance;
    if (j.motion == 7) return way == 1 ? j.tiltX : j.tiltY;
    return way == 1 ? j.offX : j.offY;
}

float dofRest(const Feature& j, int way) { return dofRest(const_cast<Feature&>(j), way); }

void setRest(Feature& j, int way, float v) {
    if (j.asBuilt && !j.posed && j.motion != 3) { j.posed = true; j.builtAt = jointRest(j); }
    dofRest(j, way) = v;
    j.exprs.erase(dofField(j, way));
}

void dofLimits(const Feature& j, int way, float& lo, float& hi) {
    if (way == 0 && j.endless && j.motion != 2 && j.motion != 3) { lo = -kEndless; hi = kEndless; return; }
    const float a = way ? j.wayMin[way - 1] : j.motionMin, b = way ? j.wayMax[way - 1] : j.motionMax;
    lo = std::min(a, b);
    hi = std::max(a, b);
}

void dofSetLimits(Feature& j, int way, float lo, float hi) {
    (way ? j.wayMin[way - 1] : j.motionMin) = lo;
    (way ? j.wayMax[way - 1] : j.motionMax) = hi;
}

void setMotion(Feature& j, int motion) {
    j.motion = std::clamp(motion, 0, kJointKinds - 1);
    j.endless = motion >= 4;
    for (const char* key : {"motionMin", "motionMax", "wayMin0", "wayMax0", "wayMin1", "wayMax1"}) j.exprs.erase(key);
    if (!motion) { j.linkJoint = -1; return; }
    if (motion != 4) { j.screwPitch = 0; j.exprs.erase("screwPitch"); }
    for (int k = 0; k < dofCount(j); k++) {
        const float at = dofRest(j, k);
        if (motion == 3) dofSetLimits(j, k, at, at + 110);
        else if (motion == 7 && k) dofSetLimits(j, k, at - 45, at + 45);
        else if (dofTurns(j, k)) dofSetLimits(j, k, at, at + 90);
        else if (motion == 5 || motion == 6) dofSetLimits(j, k, at - 10, at + 10);
        else dofSetLimits(j, k, at, at + 20);
    }
}

const char* motionName(int motion) {
    static const char* names[kJointKinds] = {"Fixed", "Turn", "Slide", "Hinge", "Cylinder", "Pin in slot", "Planar", "Ball"};
    return names[motion > 0 && motion < kJointKinds ? motion : 0];
}

// The joint that drives this one through a motion link, or nullptr
static const Feature* linkedTo(const Document& doc, const Feature& j, const Feature& first) {
    if (j.linkJoint < 0) return nullptr;
    const Feature* d = doc.find(j.linkJoint);
    return d && d != &first && d->type == FeatureType::Joint && d->motion ? d : nullptr;
}

bool dofFollows(const Document& doc, const Feature& j, int way) {
    return way == 0 ? linkedTo(doc, j, j) != nullptr : way == 1 && j.motion == 4 && j.screwPitch != 0;
}

// The value that decides this one: its own, or that of what drives it
static int keyBehind(const Document& doc, const Feature& j, int way) {
    if (way && !dofFollows(doc, j, way)) return dofKey(j.id, way);
    const Feature* f = &j;
    for (int depth = 0; depth < kLongestChain; depth++) {
        const Feature* d = linkedTo(doc, *f, j);
        if (!d) break;
        f = d;
    }
    return f->id;
}

float jointValue(const Document& doc, const Feature& j, const JointValues& values, int way) {
    if (way) {
        if (dofFollows(doc, j, way)) return j.distance + j.screwPitch * (jointValue(doc, j, values) - j.angle) / 360;
        auto it = values.find(dofKey(j.id, way));
        return it != values.end() ? it->second : dofRest(j, way);
    }
    const Feature* f = &j;
    float ratio = 1, offset = 0;
    // follow the chain of links to the joint that is really driven (no loops)
    for (int depth = 0; depth < kLongestChain; depth++) {
        const Feature* d = linkedTo(doc, *f, j);
        if (!d) break;
        offset += ratio * f->motionMin;
        ratio *= f->linkRatio;
        offset -= ratio * d->motionMin;
        f = d;
    }
    auto it = values.find(f->id);
    float v = it != values.end() ? it->second : jointRest(*f);
    return offset + ratio * v;
}

// One joint's own move at these values, in the closed assembly (hinges counted from shut, turns and
// slides from where the model puts them).
static Matrix ownMove(const Feature& placed, const float v[3]) {
    if (placed.motion == 3) {
        Feature shut = placed;
        shut.hingeAngle = 0;
        return jointMotion(shut, v[0]);
    }
    return placed.motion ? jointMotion(placed, v[0], v[1], v[2]) : MatrixIdentity();
}

static Matrix moveAt(const Document& doc, const Feature& joint, const Feature& placed, const JointValues* values) {
    float v[3] = {0, 0, 0};
    for (int k = 0; k < dofCount(joint); k++) v[k] = values ? jointValue(doc, joint, *values, k) : dofRest(joint, k);
    return ownMove(placed, v);
}

// Where the closed assembly's `body` goes for these values: its own joint, then the one it sits on...
static Matrix poseOf(const Document& doc, const BuildResult& r, int body, const JointValues& values, bool rest) {
    Matrix out = MatrixIdentity();
    for (int depth = 0; depth < kLongestChain; depth++) {
        const Feature* j = placingJoint(doc, r, body);
        if (!j) break;
        if (j->motion) out = MatrixMultiply(out, moveAt(doc, *j, placedJoint(*j, r), rest ? nullptr : &values));
        if (j->sourceId < 1 || j->sourceId == body) break;
        body = j->sourceId;  // then move with the body it sits on
    }
    return out;
}

Matrix bodyMotion(const Document& doc, const BuildResult& r, int body, const JointValues& values) {
    // back from the model (opened hinges) to the closed assembly, then out to the values asked for
    return MatrixMultiply(MatrixInvert(poseOf(doc, r, body, {}, true)), poseOf(doc, r, body, values, false));
}

std::map<int, Matrix> bodyMotions(const Document& doc, const BuildResult& r, const JointValues& values) {
    const StillAssembly still(doc, r);
    struct Pose { Matrix rest, now; };
    std::map<int, Pose> of;  // joint id -> where what it holds goes, with everything under it: each joint is worked out once
    const Pose none = {MatrixIdentity(), MatrixIdentity()};
    auto poseBy = [&](const Feature* top) {
        std::vector<const Feature*> down;  // from this joint to the first one that is known, or to what everything stands on
        Pose p = none;
        for (const Feature* j = top; j && (int)down.size() < kLongestChain;) {
            if (auto it = of.find(j->id); it != of.end()) { p = it->second; break; }
            down.push_back(j);
            if (j->sourceId < 1) break;
            j = placingJoint(doc, r, j->sourceId);
        }
        while (!down.empty()) {
            const Feature* j = down.back();
            down.pop_back();
            if (j->motion) {
                const Feature placed = placedJoint(*j, r);
                p.rest = MatrixMultiply(moveAt(doc, *j, placed, nullptr), p.rest);
                p.now = MatrixMultiply(moveAt(doc, *j, placed, &values), p.now);
            }
            of[j->id] = p;
        }
        return p;
    };
    std::map<int, Matrix> out;
    for (int b : r.bodyIds) {
        const Feature* j = placingJoint(doc, r, b);
        const Pose p = j ? poseBy(j) : none;
        out[b] = j ? MatrixMultiply(MatrixInvert(p.rest), p.now) : MatrixIdentity();
    }
    return out;
}

// ---------------------------------------------------------------------------
// Loops
// ---------------------------------------------------------------------------
// The joints from a body down to what everything stands on
static std::vector<LoopModel::Step> stepsOf(const Document& doc, const BuildResult& r, int body, int end = 1 << 30, int at = 1 << 30) {
    std::vector<LoopModel::Step> out;
    for (int depth = 0; depth < kLongestChain; depth++) {
        const Feature* j = placingJoint(doc, r, body, end, at);
        if (!j) break;
        out.push_back({j, placedJoint(*j, r)});
        if (j->sourceId < 1 || j->sourceId == body) break;
        body = j->sourceId;
    }
    return out;
}

static Matrix poseOf(const Document& doc, const std::vector<LoopModel::Step>& steps, const JointValues& values) {
    Matrix out = MatrixIdentity();
    for (const LoopModel::Step& s : steps)
        if (s.joint->motion) out = MatrixMultiply(out, moveAt(doc, *s.joint, s.placed, &values));
    return out;
}

static Vector3 turned(Vector3 v, const Matrix& m) {
    return {m.m0 * v.x + m.m4 * v.y + m.m8 * v.z, m.m1 * v.x + m.m5 * v.y + m.m9 * v.z, m.m2 * v.x + m.m6 * v.y + m.m10 * v.z};
}

// What is left between the two faces of a closing joint, all in mm: nothing but zeros when they meet
static void loopMiss(const Document& doc, const LoopModel& model, const LoopModel::Loop& l, const JointValues& values, std::vector<double>& out) {
    const Matrix A = poseOf(doc, l.a, values), B = poseOf(doc, l.b, values);
    const Vector3 d = Vector3Subtract(Vector3Transform(l.atA, A), Vector3Transform(l.at, B));
    const Vector3 n = turned(l.along, B), x = turned(l.side, B), y = Vector3CrossProduct(n, x);
    const Vector3 dn = Vector3Scale(Vector3Subtract(turned(l.alongA, A), n), model.size), dx = Vector3Scale(Vector3Subtract(turned(l.sideA, A), x), model.size);
    auto add = [&](std::initializer_list<float> v) { out.insert(out.end(), v.begin(), v.end()); };
    const int kind = l.joint.motion;
    const bool byLine = kind == 2 || kind == 4;                                     // free along the normal
    if (!byLine) add({Vector3DotProduct(d, n)});
    if (kind != 5 && kind != 6) add({Vector3DotProduct(d, x)});                     // free along X
    if (kind != 6) add({Vector3DotProduct(d, y)});
    if (kind != 7) add({dn.x, dn.y, dn.z});
    if (kind == 0 || kind == 2) add({dx.x, dx.y, dx.z});
}

// Least squares (Levenberg-Marquardt) over a few numbers. `wall`: the numbers are kept inside lo..hi.
template <class F>
static double settle(std::vector<double>& x, const std::vector<double>& lo, const std::vector<double>& hi, F&& miss, int rounds) {
    const size_t n = x.size();
    std::vector<double> r, t, best;
    miss(x, r);
    auto sum = [](const std::vector<double>& v) { double s = 0; for (double a : v) s += a * a; return s; };
    double now = sum(r), damp = 1e-4;
    for (int round = 0; round < rounds && now > 1e-10 && n; round++) {
        const size_t m = r.size();
        std::vector<double> J(m * n), H(n * n, 0), g(n, 0);
        for (size_t k = 0; k < n; k++) {
            const double step = 0.05;
            std::vector<double> p = x;
            std::vector<double> up, down;
            p[k] = x[k] + step; miss(p, up);
            p[k] = x[k] - step; miss(p, down);
            for (size_t i = 0; i < m; i++) J[i * n + k] = (up[i] - down[i]) / (2 * step);
        }
        double most = 0;
        for (size_t a = 0; a < n; a++) {
            for (size_t i = 0; i < m; i++) g[a] += J[i * n + a] * r[i];
            for (size_t b = 0; b < n; b++) for (size_t i = 0; i < m; i++) H[a * n + b] += J[i * n + a] * J[i * n + b];
            most = std::max(most, H[a * n + a]);
        }
        if (most <= 0) break;
        bool better = false;
        for (int tries = 0; tries < 10 && !better; tries++) {
            std::vector<double> M = H, s = g;  // (H + damp) s = g
            for (size_t a = 0; a < n; a++) M[a * n + a] += damp * most;
            for (size_t a = 0; a < n; a++) {
                size_t p = a;
                for (size_t b = a + 1; b < n; b++) if (std::fabs(M[b * n + a]) > std::fabs(M[p * n + a])) p = b;
                if (std::fabs(M[p * n + a]) < 1e-30) continue;
                if (p != a) { for (size_t c = 0; c < n; c++) std::swap(M[a * n + c], M[p * n + c]); std::swap(s[a], s[p]); }
                for (size_t b = a + 1; b < n; b++) {
                    const double f = M[b * n + a] / M[a * n + a];
                    for (size_t c = a; c < n; c++) M[b * n + c] -= f * M[a * n + c];
                    s[b] -= f * s[a];
                }
            }
            for (size_t a = n; a-- > 0;) {
                for (size_t c = a + 1; c < n; c++) s[a] -= M[a * n + c] * s[c];
                s[a] = std::fabs(M[a * n + a]) < 1e-30 ? 0 : s[a] / M[a * n + a];
            }
            double far = 0;
            for (double v : s) far = std::max(far, std::fabs(v));
            const double part = far > 30 ? 30 / far : 1;  // (never more than 30 degrees or mm at a time: the nearest answer is wanted)
            std::vector<double> to = x;
            for (size_t a = 0; a < n; a++) to[a] = std::clamp(x[a] - part * s[a], lo[a], hi[a]);
            miss(to, t);
            const double then = sum(t);
            if (then < now) {
                better = now - then > 1e-9 * now;
                x = to; r = t; now = then;
                damp = std::max(damp * 0.2, 1e-9);
                if (!better) return now;
            } else damp = std::min(damp * 8 + 1e-9, 1e6);
        }
        if (!better) break;
    }
    return now;
}

float solveLoops(const Document& doc, const LoopModel& model, JointValues& values, const std::vector<int>& hold) {
    if (model.empty()) return 0;
    auto held = [&](int k) { return std::find(hold.begin(), hold.end(), k) != hold.end(); };
    // Loops that share no value that can change have nothing to do with each other: the cylinders of an engine, once the crank
    // is held. Each such bunch is solved on its own, which is much quicker than all of them at once.
    std::vector<int> bunch(model.loops.size());
    for (size_t i = 0; i < bunch.size(); i++) bunch[i] = (int)i;
    std::map<int, int> first;
    for (size_t i = 0; i < bunch.size(); i++)
        for (int k : model.loops[i].keys) {
            if (held(k)) continue;
            auto [it, added] = first.insert({k, (int)i});
            if (added || bunch[it->second] == bunch[i]) continue;
            const int from = bunch[i], to = bunch[it->second];
            for (int& b : bunch) if (b == from) b = to;
        }
    JointValues v = values;
    double worst = 0;
    for (size_t one = 0; one < bunch.size(); one++) {
        if (std::find(bunch.begin(), bunch.begin() + one, bunch[one]) != bunch.begin() + one) continue;  // done already
        std::vector<const LoopModel::Loop*> of;
        for (size_t i = one; i < bunch.size(); i++) if (bunch[i] == bunch[one]) of.push_back(&model.loops[i]);
        std::vector<int> free;
        std::vector<double> x;
        for (int k : model.keys)
            if (!held(k) && std::any_of(of.begin(), of.end(), [&](const LoopModel::Loop* l) { return std::find(l->keys.begin(), l->keys.end(), k) != l->keys.end(); }))
                if (const Feature* j = doc.find(dofJoint(k))) { free.push_back(k); x.push_back(jointValue(doc, *j, values, dofWay(k))); }
        auto miss = [&](const std::vector<double>& at, std::vector<double>& out) {
            for (size_t k = 0; k < free.size(); k++) v[free[k]] = (float)at[k];
            out.clear();
            for (const LoopModel::Loop* l : of) loopMiss(doc, model, *l, v, out);
        };
        settle(x, std::vector<double>(x.size(), -1e9), std::vector<double>(x.size(), 1e9), miss, 60);
        std::vector<double> left;
        miss(x, left);
        for (double d : left) worst = std::max(worst, std::fabs(d));
    }
    values = v;
    return (float)worst;
}

LoopModel prepareLoops(const Document& doc, const BuildResult& r) {
    const StillAssembly still(doc, r);
    LoopModel out;
    for (size_t i = 0; i < doc.features.size(); i++) {
        const Feature& f = doc.features[i];
        if (f.type != FeatureType::Joint || !f.closes || f.suppressed || f.edges.size() < 2 || !r.jointFaces.count(f.id)) continue;
        LoopModel::Loop l;
        l.id = f.id;
        l.joint = placedJoint(f, r);
        l.a = stepsOf(doc, r, std::max(1, f.body));
        l.b = stepsOf(doc, r, f.sourceId);
        while (!l.a.empty() && !l.b.empty() && l.a.back().joint == l.b.back().joint) { l.a.pop_back(); l.b.pop_back(); }  // what both stand on doesn't matter
        // The place on both sides that has to be the same: on the second part as it is, on the first one before it is put there.
        const Feature& p = l.joint;
        Vector3 n, x, y;
        jointFrame(p, n, x, y);
        l.at = Vector3Add(p.edges[1].a, Vector3Scale(n, p.distance));
        if (p.motion == 3 && Vector3Distance(p.hingeA, p.hingeB) > 1e-4f) {
            l.at = p.hingeA;
            n = Vector3Normalize(Vector3Subtract(p.hingeB, p.hingeA));
            x = Vector3Perpendicular(n);
            x = Vector3Normalize(x);
        }
        l.along = n;
        l.side = x;
        Matrix back;
        if (p.asBuilt) {  // from the second part, to where it was when the loop was made, and from there to the first part
            JointValues then(p.ringAt.begin(), p.ringAt.end());
            back = MatrixMultiply(poseOf(doc, l.b, then), MatrixInvert(poseOf(doc, l.a, then)));
        } else back = MatrixInvert(jointPlacing(p));
        l.atA = Vector3Transform(l.at, back);
        l.alongA = Vector3Normalize(turned(l.along, back));
        l.sideA = Vector3Normalize(turned(l.side, back));
        for (const auto* side : {&l.a, &l.b})
            for (const LoopModel::Step& s : *side)
                for (int k = 0; k < dofCount(*s.joint); k++) {
                    const int key = keyBehind(doc, *s.joint, k);
                    if (!out.has(key)) out.keys.push_back(key);
                    if (std::find(l.keys.begin(), l.keys.end(), key) == l.keys.end()) l.keys.push_back(key);
                }
        out.loops.push_back(std::move(l));
    }
    if (out.empty()) return out;
    out.size = std::clamp(Vector3Distance(r.boundsMin, r.boundsMax) / 4, 1.0f, 1000.0f);
    std::sort(out.keys.begin(), out.keys.end(), [&](int a, int b) {
        const int i = doc.indexOf(dofJoint(a)), k = doc.indexOf(dofJoint(b));
        return i != k ? i < k : dofWay(a) < dofWay(b);
    });
    // Which ones follow: as many as the loops decide, the latest in the timeline first. Looked at a little away from where
    // the model rests, because a crank that stands straight up or down decides nothing there.
    JointValues at;
    std::vector<int> first = {out.keys.empty() ? 0 : out.keys[0]};
    if (!out.keys.empty()) at[first[0]] = jointValue(doc, *doc.find(dofJoint(first[0])), {}, dofWay(first[0])) + 7;
    if (solveLoops(doc, out, at, first) > kLoopClosed) at.clear();
    std::vector<std::vector<double>> known;  // directions that are decided already
    for (size_t k = out.keys.size(); k-- > 0;) {
        const int key = out.keys[k];
        const float v = at.count(key) ? at[key] : jointValue(doc, *doc.find(dofJoint(key)), {}, dofWay(key));
        std::vector<double> up, down;
        JointValues t = at;
        t[key] = v + 0.1f;
        for (const LoopModel::Loop& l : out.loops) loopMiss(doc, out, l, t, up);
        t[key] = v - 0.1f;
        for (const LoopModel::Loop& l : out.loops) loopMiss(doc, out, l, t, down);
        double whole = 0, left = 0;
        for (size_t i = 0; i < up.size(); i++) { up[i] = (up[i] - down[i]) / 0.2; whole += up[i] * up[i]; }
        for (const auto& e : known) {
            double dot = 0;
            for (size_t i = 0; i < up.size(); i++) dot += e[i] * up[i];
            for (size_t i = 0; i < up.size(); i++) up[i] -= dot * e[i];
        }
        for (double d : up) left += d * d;
        if (left < 1e-4 * whole || left < 1e-8) continue;
        for (double& d : up) d /= std::sqrt(left);
        known.push_back(up);
        out.followers.push_back(key);
    }
    return out;
}

std::vector<std::pair<int, float>> valuesUnder(const Document& doc, const BuildResult& r, const std::vector<int>& bodies) {
    const StillAssembly still(doc, r);
    std::vector<std::pair<int, float>> out;
    for (int body : bodies)
        for (int key : keysOf(doc, r, body))
            if (std::none_of(out.begin(), out.end(), [&](const auto& p) { return p.first == key; }))
                out.push_back({key, jointValue(doc, *doc.find(dofJoint(key)), {}, dofWay(key))});
    return out;
}

void followFromNow(Document& doc, const BuildResult& r) {
    std::vector<std::pair<int, std::vector<std::pair<int, float>>>> under;
    for (const Feature& f : doc.features)
        if (f.type == FeatureType::Joint && f.asBuilt && !f.posed && !f.suppressed && f.edges.size() >= 2)
            under.push_back({f.id, valuesUnder(doc, r, f.closes ? std::vector<int>{std::max(1, f.body), f.sourceId} : std::vector<int>{f.sourceId})});
    for (auto& [id, values] : under) {
        Feature& f = *doc.find(id);
        f.posed = true;
        f.builtAt = jointRest(f);
        f.ringAt = values;
    }
}

Matrix poseThen(const Document& doc, const BuildResult& r, int body, const std::vector<std::pair<int, float>>& then, int end, int at) {
    return poseOf(doc, stepsOf(doc, r, body, end, at), JointValues(then.begin(), then.end()));
}

bool closeLoops(const Document& doc, const BuildResult& r, JointValues& values, std::vector<int>& open) {
    const StillAssembly still(doc, r);
    values.clear();
    open.clear();
    const LoopModel model = prepareLoops(doc, r);
    if (model.empty()) return false;
    auto apart = [&](const LoopModel::Loop& l, const JointValues& v) {
        std::vector<double> left;
        loopMiss(doc, model, l, v, left);
        double worst = 0;
        for (double d : left) worst = std::max(worst, std::fabs(d));
        return worst;
    };
    bool shut = true;
    for (const LoopModel::Loop& l : model.loops) shut = shut && apart(l, {}) < kLoopClosed / 2;
    if (shut) return false;
    std::vector<int> typed;  // numbers with a formula stay what the formula says
    for (int k : model.keys)
        if (const Feature* j = doc.find(dofJoint(k)); j && j->exprs.count(dofField(*j, dofWay(k)))) typed.push_back(k);
    std::vector<int> drivers = typed, wanted = typed;
    for (int k : model.keys) if (!model.follows(k)) drivers.push_back(k);
    for (int k : doc.loopHold) if (model.has(k)) wanted.push_back(k);
    // What was changed just now stays, then what the loop is driven by, then only the formulas. When that ends in a dead end,
    // it is tried from other places too.
    for (const std::vector<int>& hold : {wanted, drivers, typed}) {
        if (&hold == &wanted && wanted.size() == typed.size()) continue;
        for (float nudge : {0.0f, 40.0f, -40.0f, 100.0f, -100.0f}) {
            JointValues v;
            if (nudge)
                for (size_t k = 0; k < model.keys.size(); k++)
                    if (const Feature* j = doc.find(dofJoint(model.keys[k])); dofTurns(*j, dofWay(model.keys[k])) && std::find(hold.begin(), hold.end(), model.keys[k]) == hold.end())
                        v[model.keys[k]] = dofRest(*j, dofWay(model.keys[k])) + (k % 2 ? -nudge : nudge);
            if (solveLoops(doc, model, v, hold) > kLoopClosed) continue;
            for (int k : model.keys) {
                const Feature* j = doc.find(dofJoint(k));
                float to = jointValue(doc, *j, v, dofWay(k));
                if (dofTurns(*j, dofWay(k)) && std::fabs(to - dofRest(*j, dofWay(k))) > 180) to = std::remainder(to, 360.0f);
                if (std::fabs(to - dofRest(*j, dofWay(k))) > 1e-4f) values[k] = to;
            }
            return !values.empty();
        }
    }
    for (const LoopModel::Loop& l : model.loops) if (apart(l, {}) >= kLoopClosed) open.push_back(l.id);
    return false;
}

std::vector<int> keysOf(const Document& doc, const BuildResult& r, int body) {
    const StillAssembly still(doc, r);
    std::vector<int> out;
    for (const LoopModel::Step& s : stepsOf(doc, r, body))
        for (int k = 0; k < dofCount(*s.joint); k++)
            if (const int key = keyBehind(doc, *s.joint, k); std::find(out.begin(), out.end(), key) == out.end()) out.push_back(key);
    return out;
}

void pullTo(const Document& doc, const BuildResult& r, const LoopModel& model, JointValues& values, const std::vector<int>& keys,
            int body, Vector3 at, Vector3 eye, Vector3 dir, const std::map<int, std::pair<float, float>>& limits) {
    // Loops that only follow from what is pulled on (the other cylinders of an engine) are left out, and closed again afterwards.
    if (model.loops.size() > 1 && std::any_of(keys.begin(), keys.end(), [&](int k) { return model.has(k); })) {
        std::vector<int> in = keys;
        std::vector<char> takes(model.loops.size(), 0);
        for (bool more = true; more;) {
            more = false;
            for (size_t i = 0; i < takes.size(); i++) {
                const std::vector<int>& own = model.loops[i].keys;
                if (takes[i] || std::none_of(own.begin(), own.end(), [&](int k) { return model.follows(k) && std::find(in.begin(), in.end(), k) != in.end(); })) continue;
                takes[i] = more = true;
                in.insert(in.end(), own.begin(), own.end());
            }
        }
        LoopModel some;
        some.size = model.size;
        for (size_t i = 0; i < takes.size(); i++) if (takes[i]) some.loops.push_back(model.loops[i]);
        if (some.loops.size() < model.loops.size()) {
            for (int k : model.keys)
                if (std::any_of(some.loops.begin(), some.loops.end(), [&](const LoopModel::Loop& l) { return std::find(l.keys.begin(), l.keys.end(), k) != l.keys.end(); })) {
                    some.keys.push_back(k);
                    if (model.follows(k)) some.followers.push_back(k);
                }
            JointValues v = values;
            pullTo(doc, r, some, v, keys, body, at, eye, dir, limits);
            std::vector<int> stay;
            for (int k : model.keys) if (!model.follows(k)) stay.push_back(k);
            if (solveLoops(doc, model, v, stay) <= kLoopClosed) { values = v; return; }
            // (one of the others can't follow that far: then all of them have a say)
        }
    }
    std::vector<int> all;
    std::vector<double> x, lo, hi;
    const bool inLoop = std::any_of(keys.begin(), keys.end(), [&](int k) { return model.has(k); });
    auto add = [&](int key, bool walls) {
        const Feature* j = doc.find(dofJoint(key));
        if (!j || std::find(all.begin(), all.end(), key) != all.end()) return;
        float a = -kEndless, b = kEndless;
        if (walls) dofLimits(*j, dofWay(key), a, b);
        if (auto l = limits.find(key); l != limits.end() && walls) { a = std::max(a, l->second.first); b = std::min(b, l->second.second); }
        all.push_back(key);
        lo.push_back(a);
        hi.push_back(std::max(a, b));
        x.push_back(std::clamp(jointValue(doc, *j, values, dofWay(key)), a, std::max(a, b)));
    };
    for (int k : keys) add(k, !model.follows(k));
    if (inLoop) for (int k : model.keys) add(k, !model.follows(k));
    const std::vector<LoopModel::Step> steps = stepsOf(doc, r, body);
    const Matrix home = MatrixInvert(poseOf(doc, steps, {}));
    const Vector3 hold = Vector3Transform(at, home);
    const std::vector<double> from = x;
    dir = Vector3Normalize(dir);
    JointValues v = values;
    auto miss = [&](const std::vector<double>& to, std::vector<double>& out) {
        for (size_t k = 0; k < all.size(); k++) v[all[k]] = (float)to[k];
        out.clear();
        const Vector3 w = Vector3Subtract(Vector3Transform(hold, poseOf(doc, steps, v)), eye);
        const Vector3 off = Vector3Subtract(w, Vector3Scale(dir, Vector3DotProduct(w, dir)));
        out.insert(out.end(), {off.x, off.y, off.z});
        for (size_t k = 0; k < all.size(); k++) out.push_back((to[k] - from[k]) * 0.002);  // what doesn't help stays
        if (inLoop) {
            const size_t first = out.size();
            for (const LoopModel::Loop& l : model.loops) loopMiss(doc, model, l, v, out);
            for (size_t k = first; k < out.size(); k++) out[k] *= 30;  // (parts stay together, whatever the mouse does)
        }
    };
    auto offBy = [&](const std::vector<double>& to) {
        for (size_t k = 0; k < all.size(); k++) v[all[k]] = (float)to[k];
        const Vector3 w = Vector3Subtract(Vector3Transform(hold, poseOf(doc, steps, v)), eye);
        return Vector3Length(Vector3Subtract(w, Vector3Scale(dir, Vector3DotProduct(w, dir))));
    };
    const float before = offBy(x);
    settle(x, lo, hi, miss, 25);
    if (float best = offBy(x); inLoop && best > 1 && best > before * 0.95f) {
        // A piston at the end of its stroke: whichever way the crank turns it hardly moves at first. Push it over.
        for (size_t d = 0; d < all.size(); d++) {
            const Feature* j = doc.find(dofJoint(all[d]));
            if (!model.has(all[d]) || model.follows(all[d]) || !dofTurns(*j, dofWay(all[d]))) continue;
            for (double push : {-6.0, 6.0}) {
                std::vector<double> y = from;
                y[d] = std::clamp(from[d] + push, lo[d], hi[d]);
                JointValues w = values;
                for (size_t k = 0; k < all.size(); k++) w[all[k]] = (float)y[k];
                if (solveLoops(doc, model, w, {all[d]}) > kLoopClosed) continue;
                for (size_t k = 0; k < all.size(); k++) y[k] = std::clamp((double)w[all[k]], lo[k], hi[k]);
                settle(y, lo, hi, miss, 25);
                if (const float now = offBy(y); now < best * 0.95f) { best = now; x = y; }
            }
        }
    }
    for (size_t k = 0; k < all.size(); k++) v[all[k]] = (float)x[k];
    if (inLoop) {  // exactly closed again
        std::vector<int> stay;
        for (int k : model.keys) if (!model.follows(k)) stay.push_back(k);
        if (solveLoops(doc, model, v, stay) > kLoopClosed) return;
    }
    values = v;
}

// Volume, centre of mass and the sum of x*x^T over the material of these bodies together
static bool massOf(const BuildResult& r, const std::vector<int>& bodies, double& volume, Vector3& centre, double second[3][3]) {
    Vector3 first{0, 0, 0};
    volume = 0;
    for (size_t i = 0; i < r.bodyIds.size(); i++) {
        if (std::find(bodies.begin(), bodies.end(), r.bodyIds[i]) == bodies.end()) continue;
        for (size_t t = r.bodyTris[i].first; t < r.bodyTris[i].second; t++) {
            Vector3 a = r.tris[t].a, b = r.tris[t].b, c = r.tris[t].c;
            double v6 = Vector3DotProduct(a, Vector3CrossProduct(b, c));  // 6 x the tetrahedron to the origin
            volume += v6 / 6;
            Vector3 s = Vector3Add(Vector3Add(a, b), c);
            first = Vector3Add(first, Vector3Scale(s, (float)(v6 / 24)));
            float pa[3] = {a.x, a.y, a.z}, pb[3] = {b.x, b.y, b.z}, pc[3] = {c.x, c.y, c.z}, ps[3] = {s.x, s.y, s.z};
            for (int p = 0; p < 3; p++)
                for (int q = 0; q < 3; q++)
                    second[p][q] += v6 / 120 * (pa[p] * pa[q] + pb[p] * pb[q] + pc[p] * pc[q] + ps[p] * ps[q]);
        }
    }
    if (volume <= 1e-6) return false;
    centre = Vector3Scale(first, (float)(1 / volume));
    return true;
}

std::vector<GravityJoint> prepareGravity(const Document& doc, const BuildResult& r,
                                         const std::map<int, std::pair<float, float>>& limits) {
    const StillAssembly still(doc, r);
    std::vector<GravityJoint> out;
    const LoopModel loops = prepareLoops(doc, r);
    for (const Feature* j : movingJoints(doc, r)) for (int way = 0; way < dofCount(*j); way++) {
        const int key = dofKey(j->id, way);
        if (dofFollows(doc, *j, way) || loops.follows(key)) continue;  // moved by another one
        GravityJoint g;
        g.jointId = j->id;
        g.way = way;
        if (loops.has(key)) {
            for (int b : r.bodyIds) {
                const std::vector<int> own = keysOf(doc, r, b);
                GravityJoint::Part p{b, 0, {}, {}};
                if (std::any_of(own.begin(), own.end(), [&](int k) { return loops.has(k); }) && massOf(r, {b}, p.volume, p.centre, p.second)) g.ring.push_back(p);
            }
            if (g.ring.empty()) continue;
        } else {
            std::vector<int> bodies = carriedBodies(doc, r, std::max(1, j->body));
            bodies.push_back(std::max(1, j->body));
            if (!massOf(r, bodies, g.volume, g.centre, g.second)) continue;
        }
        dofLimits(*j, way, g.lo, g.hi);
        if (auto it = limits.find(key); it != limits.end()) { g.lo = it->second.first; g.hi = it->second.second; }
        out.push_back(g);
    }
    return out;
}

// A whole loop falling: one value drives it, and how heavy that feels changes with how it stands.
static void ringStep(const Document& doc, const BuildResult& r, const LoopModel& loops, const GravityJoint& g, JointValues& values, JointValues& speeds, float dt) {
    const int key = g.key();
    std::vector<int> hold;
    for (int k : loops.keys) if (!loops.follows(k)) hold.push_back(k);
    if (std::find(hold.begin(), hold.end(), key) == hold.end()) hold.push_back(key);
    float v = jointValue(doc, *doc.find(g.jointId), values, g.way), w = speeds.count(key) ? speeds[key] : 0;
    auto at = [&](float x, JointValues& to) { to = values; to[key] = x; return solveLoops(doc, loops, to, hold) <= kLoopClosed; };
    // the slope of the height energy, and the inertia, both per degree or mm of the driving value (per unit density)
    auto feel = [&](double& slope, double& inertia) {
        const float step = 0.05f;
        JointValues up, down;
        if (!at(v + step, up) || !at(v - step, down)) return false;
        slope = 0;
        inertia = 1e-9;
        for (const GravityJoint::Part& p : g.ring) {
            const Matrix a = bodyMotion(doc, r, p.body, up), b = bodyMotion(doc, r, p.body, down);
            const double d[3][4] = {{a.m0 - b.m0, a.m4 - b.m4, a.m8 - b.m8, a.m12 - b.m12}, {a.m1 - b.m1, a.m5 - b.m5, a.m9 - b.m9, a.m13 - b.m13}, {a.m2 - b.m2, a.m6 - b.m6, a.m10 - b.m10, a.m14 - b.m14}};
            const double c[3] = {p.centre.x, p.centre.y, p.centre.z};
            double S[4][4];
            for (int i = 0; i < 4; i++) for (int k = 0; k < 4; k++) S[i][k] = i < 3 && k < 3 ? p.second[i][k] : i < 3 ? p.volume * c[i] : k < 3 ? p.volume * c[k] : p.volume;
            for (const auto& row : d) for (int i = 0; i < 4; i++) for (int k = 0; k < 4; k++) inertia += row[i] * S[i][k] * row[k] / (4 * step * step);
            slope += 9810 * p.volume * (d[1][0] * c[0] + d[1][1] * c[1] + d[1][2] * c[2] + d[1][3]) / (2 * step);
        }
        return true;
    };
    double slope, inertia;
    if (!feel(slope, inertia)) { speeds[key] = 0; return; }
    const int sub = std::max(1, (int)std::ceil(dt * 240));
    const float h = dt / sub;
    for (int s = 0; s < sub; s++) {
        w += (float)(-slope / inertia * h) - 1.2f * w * h;
        float to = v + w * h;
        JointValues next;
        const bool stop = to < g.lo || to > g.hi;
        to = std::clamp(to, g.lo, g.hi);
        if (!at(to, next)) { w *= -0.3f; continue; }  // as far as the loop goes
        v = to;
        values = next;
        const double before = inertia;
        if (stop) w *= -0.3f;
        if (!feel(slope, inertia)) { w = 0; break; }
        w *= (float)std::sqrt(before / inertia);  // (the same energy)
    }
    speeds[key] = w;
}

void gravityStep(const Document& doc, const BuildResult& r, const std::vector<GravityJoint>& model,
                 JointValues& values, JointValues& speeds, float dt) {
    const StillAssembly still(doc, r);
    const Vector3 gravity = {0, -9810, 0};  // mm/s^2, Y is up
    const float friction = 1.2f;            // per second: how fast swinging dies down
    const float bounce = 0.3f;              // speed kept when it hits a stop
    int sub = std::max(1, (int)std::ceil(dt * 600));
    float h = dt / sub;
    LoopModel loops;
    if (std::any_of(model.begin(), model.end(), [](const GravityJoint& g) { return !g.ring.empty(); })) loops = prepareLoops(doc, r);
    for (const GravityJoint& g : model) {
        if (!g.ring.empty()) { ringStep(doc, r, loops, g, values, speeds, dt); continue; }
        const Feature* j = doc.find(g.jointId);
        if (!j || !j->motion) continue;
        Feature pj = placedJoint(*j, r);
        int body = std::max(1, j->body);
        // How hard it is to get going: the body's mass for a slide, its inertia about the axis for a turn.
        double inertia = g.volume;
        const int key = g.key();
        const bool turns = dofTurns(*j, g.way);
        if (turns) {
            Vector3 p, u;
            if (j->motion == 3) { p = pj.hingeA; u = Vector3Normalize(Vector3Subtract(pj.hingeB, pj.hingeA)); }
            else {
                Vector3 n, x, y;
                jointFrame(pj, n, x, y);
                p = Vector3Add(pj.edges[1].a, Vector3Scale(n, pj.distance));
                u = g.way == 0 ? n : g.way == 1 ? x : y;
            }
            // the axis is on the closed assembly; the mass is measured where the model shows it
            if (auto it = r.bodyPose.find(body); it != r.bodyPose.end()) {
                Vector3 q = Vector3Transform(Vector3Add(p, u), it->second);
                p = Vector3Transform(p, it->second);
                u = Vector3Normalize(Vector3Subtract(q, p));
            }
            double pv[3] = {p.x, p.y, p.z}, cv[3] = {g.centre.x, g.centre.y, g.centre.z}, uv[3] = {u.x, u.y, u.z};
            double M[3][3], tr = 0, uMu = 0;
            for (int a = 0; a < 3; a++)
                for (int b = 0; b < 3; b++)
                    M[a][b] = g.second[a][b] - g.volume * (pv[a] * cv[b] + cv[a] * pv[b]) + g.volume * pv[a] * pv[b];
            for (int a = 0; a < 3; a++) {
                tr += M[a][a];
                for (int b = 0; b < 3; b++) uMu += uv[a] * M[a][b] * uv[b];
            }
            inertia = std::max(tr - uMu, g.volume * 1e-2);
        }
        float v = jointValue(doc, *j, values, g.way);
        float w = speeds.count(key) ? speeds[key] : 0;
        // height energy of the centre of mass at value x (per unit density)
        JointValues trial = values;
        auto energy = [&](float x) {
            trial[key] = x;
            Vector3 c = Vector3Transform(g.centre, bodyMotion(doc, r, body, trial));
            return -g.volume * Vector3DotProduct(gravity, c);
        };
        float step = !turns ? 0.01f : 0.05f;  // mm or degrees, for the slope of the energy
        for (int s = 0; s < sub; s++) {
            double slope = (energy(v + step) - energy(v - step)) / (2 * step);  // per degree (or mm)
            double acc;
            if (!turns) acc = -slope / inertia;  // mm/s^2
            else {
                double perRad = slope * 180 / PI;
                acc = -perRad / inertia * 180 / PI;  // deg/s^2
            }
            w += (float)(acc * h) - friction * w * h;
            v += w * h;
            if (v < g.lo) { v = g.lo; w = -w * bounce; if (std::fabs(w) < 4) w = 0; }
            if (v > g.hi) { v = g.hi; w = -w * bounce; if (std::fabs(w) < 4) w = 0; }
        }
        values[key] = v;
        speeds[key] = w;
    }
}
