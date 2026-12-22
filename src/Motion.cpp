#include "Motion.h"
#include "raymath.h"

#include <algorithm>
#include <cmath>

std::vector<const Feature*> movingJoints(const Document& doc, const BuildResult& r) {
    std::vector<const Feature*> out;
    for (int b : r.bodyIds)
        if (const Feature* j = placingJoint(doc, r, b); j && j->motion && std::find(out.begin(), out.end(), j) == out.end()) out.push_back(j);
    std::sort(out.begin(), out.end(), [&](const Feature* a, const Feature* b) { return doc.indexOf(a->id) < doc.indexOf(b->id); });
    return out;
}

float jointValue(const Document& doc, const Feature& j, const JointValues& values) {
    const Feature* f = &j;
    float ratio = 1, offset = 0;
    // follow the chain of links to the joint that is really driven (at most a few steps, no loops)
    for (int depth = 0; depth < 8 && f->linkJoint >= 0; depth++) {
        const Feature* d = doc.find(f->linkJoint);
        if (!d || d == &j || d->type != FeatureType::Joint || !d->motion) break;
        offset += ratio * f->motionMin;
        ratio *= f->linkRatio;
        offset -= ratio * d->motionMin;
        f = d;
    }
    auto it = values.find(f->id);
    float v = it != values.end() ? it->second : jointRest(*f);
    return offset + ratio * v;
}

// One joint's own move at value v, in the closed assembly (hinges counted from shut, turns and
// slides from where the model puts them).
static Matrix ownMove(const Feature& placed, float v) {
    if (placed.motion == 3) {
        Feature shut = placed;
        shut.hingeAngle = 0;
        return jointMotion(shut, v);
    }
    return placed.motion ? jointMotion(placed, v) : MatrixIdentity();
}

// Where the closed assembly's `body` goes for these values: its own joint, then the one it sits on...
static Matrix poseOf(const Document& doc, const BuildResult& r, int body, const JointValues& values, bool rest) {
    Matrix out = MatrixIdentity();
    for (int depth = 0; depth < 16; depth++) {
        const Feature* j = placingJoint(doc, r, body);
        if (!j) break;
        float v = rest ? jointRest(*j) : jointValue(doc, *j, values);
        out = MatrixMultiply(out, ownMove(placedJoint(*j, r), v));
        if (j->sourceId < 1 || j->sourceId == body) break;
        body = j->sourceId;  // then move with the body it sits on
    }
    return out;
}

Matrix bodyMotion(const Document& doc, const BuildResult& r, int body, const JointValues& values) {
    // back from the model (opened hinges) to the closed assembly, then out to the values asked for
    return MatrixMultiply(MatrixInvert(poseOf(doc, r, body, {}, true)), poseOf(doc, r, body, values, false));
}

std::vector<GravityJoint> prepareGravity(const Document& doc, const BuildResult& r,
                                         const std::map<int, std::pair<float, float>>& limits) {
    std::vector<GravityJoint> out;
    for (const Feature* j : movingJoints(doc, r)) {
        if (j->linkJoint >= 0) continue;  // driven by another joint
        GravityJoint g;
        g.jointId = j->id;
        std::vector<int> bodies = carriedBodies(doc, r, std::max(1, j->body));
        bodies.push_back(std::max(1, j->body));
        Vector3 first{0, 0, 0};
        for (size_t i = 0; i < r.bodyIds.size(); i++) {
            if (std::find(bodies.begin(), bodies.end(), r.bodyIds[i]) == bodies.end()) continue;
            for (size_t t = r.bodyTris[i].first; t < r.bodyTris[i].second; t++) {
                Vector3 a = r.tris[t].a, b = r.tris[t].b, c = r.tris[t].c;
                double v6 = Vector3DotProduct(a, Vector3CrossProduct(b, c));  // 6 x the tetrahedron to the origin
                g.volume += v6 / 6;
                Vector3 s = Vector3Add(Vector3Add(a, b), c);
                first = Vector3Add(first, Vector3Scale(s, (float)(v6 / 24)));
                float pa[3] = {a.x, a.y, a.z}, pb[3] = {b.x, b.y, b.z}, pc[3] = {c.x, c.y, c.z}, ps[3] = {s.x, s.y, s.z};
                for (int p = 0; p < 3; p++)
                    for (int q = 0; q < 3; q++)
                        g.second[p][q] += v6 / 120 * (pa[p] * pa[q] + pb[p] * pb[q] + pc[p] * pc[q] + ps[p] * ps[q]);
            }
        }
        if (g.volume <= 1e-6) continue;
        g.centre = Vector3Scale(first, (float)(1 / g.volume));
        g.lo = std::min(j->motionMin, j->motionMax);
        g.hi = std::max(j->motionMin, j->motionMax);
        if (auto it = limits.find(j->id); it != limits.end()) { g.lo = it->second.first; g.hi = it->second.second; }
        out.push_back(g);
    }
    return out;
}

void gravityStep(const Document& doc, const BuildResult& r, const std::vector<GravityJoint>& model,
                 JointValues& values, JointValues& speeds, float dt) {
    const Vector3 gravity = {0, -9810, 0};  // mm/s^2, Y is up
    const float friction = 1.2f;            // per second: how fast swinging dies down
    const float bounce = 0.3f;              // speed kept when it hits a stop
    int sub = std::max(1, (int)std::ceil(dt * 600));
    float h = dt / sub;
    for (const GravityJoint& g : model) {
        const Feature* j = doc.find(g.jointId);
        if (!j || !j->motion) continue;
        Feature pj = placedJoint(*j, r);
        int body = std::max(1, j->body);
        // How hard it is to get going: the body's mass for a slide, its inertia about the axis for a turn.
        double inertia = g.volume;
        if (j->motion != 2) {
            Vector3 p, u;
            if (j->motion == 3) { p = pj.hingeA; u = Vector3Normalize(Vector3Subtract(pj.hingeB, pj.hingeA)); }
            else { u = Vector3Normalize(pj.edges[1].n1); p = Vector3Add(pj.edges[1].a, Vector3Scale(u, pj.distance)); }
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
        float v = values.count(j->id) ? values[j->id] : jointRest(*j);
        float w = speeds.count(j->id) ? speeds[j->id] : 0;
        // height energy of the centre of mass at value x (per unit density)
        JointValues trial = values;
        auto energy = [&](float x) {
            trial[j->id] = x;
            Vector3 c = Vector3Transform(g.centre, bodyMotion(doc, r, body, trial));
            return -g.volume * Vector3DotProduct(gravity, c);
        };
        float step = j->motion == 2 ? 0.01f : 0.05f;  // mm or degrees, for the slope of the energy
        for (int s = 0; s < sub; s++) {
            double slope = (energy(v + step) - energy(v - step)) / (2 * step);  // per degree (or mm)
            double acc;
            if (j->motion == 2) acc = -slope / inertia;  // mm/s^2
            else {
                double perRad = slope * 180 / PI;
                acc = -perRad / inertia * 180 / PI;  // deg/s^2
            }
            w += (float)(acc * h) - friction * w * h;
            v += w * h;
            if (v < g.lo) { v = g.lo; w = -w * bounce; if (std::fabs(w) < 4) w = 0; }
            if (v > g.hi) { v = g.hi; w = -w * bounce; if (std::fabs(w) < 4) w = 0; }
        }
        values[j->id] = v;
        speeds[j->id] = w;
    }
}
