#include "rme/physics/ElasticSurface.hpp"
#include <algorithm>
#include <cmath>
#include <map>
#include <numbers>
#include <stdexcept>
#include <unordered_set>
namespace rme::physics::tmamts
{
namespace
{
void require(bool v, const char *m)
{
    if (!v)
        throw std::invalid_argument(m);
}
bool finite(Vec3 p)
{
    return std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z);
}
double norm2(Vec3 p)
{
    return double(p.x) * p.x + double(p.y) * p.y + double(p.z) * p.z;
}
double mag(Vec3 p)
{
    return std::sqrt(norm2(p));
}
// Twelve independent coordinates give an exact chain-rule derivative of signed atan2 curvature.
struct Jet
{
    double v = 0;
    std::array<double, 12> d{};
    Jet(double x = 0) : v(x)
    {
    }
};
Jet operator+(Jet a, Jet b)
{
    a.v += b.v;
    for (int i = 0; i < 12; ++i)
        a.d[i] += b.d[i];
    return a;
}
Jet operator-(Jet a, Jet b)
{
    a.v -= b.v;
    for (int i = 0; i < 12; ++i)
        a.d[i] -= b.d[i];
    return a;
}
Jet operator*(Jet a, Jet b)
{
    Jet c(a.v * b.v);
    for (int i = 0; i < 12; ++i)
        c.d[i] = a.d[i] * b.v + a.v * b.d[i];
    return c;
}
Jet operator/(Jet a, Jet b)
{
    Jet c(a.v / b.v);
    for (int i = 0; i < 12; ++i)
        c.d[i] = (a.d[i] - c.v * b.d[i]) / b.v;
    return c;
}
Jet root(Jet a)
{
    Jet c(std::sqrt(a.v));
    for (int i = 0; i < 12; ++i)
        c.d[i] = a.d[i] / (2 * c.v);
    return c;
}
Jet angle(Jet y, Jet x)
{
    Jet c(std::atan2(y.v, x.v));
    double q = x.v * x.v + y.v * y.v;
    for (int i = 0; i < 12; ++i)
        c.d[i] = (x.v * y.d[i] - y.v * x.d[i]) / q;
    return c;
}
struct J3
{
    Jet x, y, z;
    J3 operator-(J3 b) const
    {
        return {x - b.x, y - b.y, z - b.z};
    }
};
J3 crossj(J3 a, J3 b)
{
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
Jet dotj(J3 a, J3 b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z;
}
J3 unitj(J3 a)
{
    auto n = root(dotj(a, a));
    return {a.x / n, a.y / n, a.z / n};
}
double wrapped(double a)
{
    return std::remainder(a, 2 * std::numbers::pi);
}
struct Closest
{
    Vec3 delta{};
    std::array<double, 4> coeff{};
};
Closest vf(const std::array<Vec3, 4> &p)
{
    Vec3 e = p[2] - p[1], f = p[3] - p[1], q = p[0] - p[1];
    double a = norm2(e), b = dot(e, f), c = norm2(f), det = a * c - b * b;
    Closest best;
    double dist = INFINITY;
    auto use = [&](double u, double v) {
        Vec3 d = q - e * float(u) - f * float(v);
        double r = norm2(d);
        if (r < dist)
        {
            dist = r;
            best = {d, {1, -(1 - u - v), -u, -v}};
        }
    };
    if (det > 1e-14 * a * c)
    {
        double u = (c * dot(q, e) - b * dot(q, f)) / det, v = (a * dot(q, f) - b * dot(q, e)) / det;
        if (u >= 0 && v >= 0 && u + v <= 1)
            use(u, v);
    }
    use(a > 1e-30 ? std::clamp(double(dot(q, e)) / a, 0., 1.) : 0, 0);
    use(0, c > 1e-30 ? std::clamp(double(dot(q, f)) / c, 0., 1.) : 0);
    Vec3 d = p[3] - p[2];
    double t = norm2(d) > 1e-30 ? std::clamp(double(dot(p[0] - p[2], d)) / norm2(d), 0., 1.) : 0;
    use(1 - t, t);
    return best;
}
Closest ee(const std::array<Vec3, 4> &p)
{
    Vec3 e = p[1] - p[0], f = p[3] - p[2], r = p[0] - p[2];
    double a = norm2(e), b = dot(e, f), c = norm2(f), d = dot(e, r), v = dot(f, r), s = 0, t = 0;
    if (a < 1e-24)
        t = c > 1e-24 ? std::clamp(v / c, 0., 1.) : 0;
    else if (c < 1e-24)
        s = std::clamp(-d / a, 0., 1.);
    else
    {
        double den = a * c - b * b;
        s = den > 1e-14 * a * c ? std::clamp((b * v - c * d) / den, 0., 1.) : 0;
        t = (b * s + v) / c;
        if (t < 0)
        {
            t = 0;
            s = std::clamp(-d / a, 0., 1.);
        }
        else if (t > 1)
        {
            t = 1;
            s = std::clamp((b - d) / a, 0., 1.);
        }
    }
    return {p[0] + e * float(s) - p[2] - f * float(t), {1 - s, s, -(1 - t), -t}};
}
} // namespace
HingeEvaluation evaluateHinge(const std::array<Vec3, 4> &p)
{
    for (auto v : p)
        require(finite(v), "nonfinite hinge");
    Vec3 e = p[1] - p[0], n = cross(e, p[2] - p[0]), m = cross(p[3] - p[0], e);
    if (norm2(e) < 1e-20 || norm2(n) <= 1e-14 * norm2(e) * norm2(p[2] - p[0]) ||
        norm2(m) <= 1e-14 * norm2(e) * norm2(p[3] - p[0]))
        return {};
    J3 v[4];
    for (int i = 0; i < 4; ++i)
    {
        v[i] = {Jet(p[i].x), Jet(p[i].y), Jet(p[i].z)};
        v[i].x.d[3 * i] = v[i].y.d[3 * i + 1] = v[i].z.d[3 * i + 2] = 1;
    }
    J3 edge = unitj(v[1] - v[0]), a = unitj(crossj(v[1] - v[0], v[2] - v[0])),
       b = unitj(crossj(v[3] - v[0], v[1] - v[0]));
    Jet theta = angle(dotj(edge, crossj(a, b)), dotj(a, b));
    HingeEvaluation out;
    out.valid = true;
    out.angle = theta.v;
    for (int i = 0; i < 4; ++i)
        out.gradient[i] = {float(theta.d[3 * i]), float(theta.d[3 * i + 1]), float(theta.d[3 * i + 2])};
    return out;
}
struct ElasticSurface::Impl
{
    struct Face
    {
        std::array<uint32_t, 3> id;
        Metric rest;
        std::array<double, 3> lambda{};
    };
    struct Hinge
    {
        std::array<uint32_t, 4> id;
        double rest, dual, area, lambda = 0;
    };
    struct Contact
    {
        std::array<uint32_t, 4> id;
        std::array<double, 4> coeff;
        Vec3 n;
        double lambda = 0;
    };
    ElasticConfig cfg;
    ElasticStats stats;
    bool obstacleSharedIds = false;
    std::vector<Vec3> restPositions, obstacleRest;
    struct KeyHash
    {
        size_t operator()(const std::array<uint32_t, 5> &k) const
        {
            size_t h = 1469598103934665603ull;
            for (auto x : k)
                h = (h ^ x) * 1099511628211ull;
            return h;
        }
    };
    std::unordered_set<std::array<uint32_t, 5>, KeyHash> activeFeatures, excludedRest;
    std::vector<Vertex> output, work, obstacle, obstaclePrevious;
    std::vector<uint32_t> indices, obstacleIds;
    std::vector<Vec3> x, old, velocity, targets, previousTargets;
    std::vector<double> baseInv, w;
    std::vector<float> mobility;
    std::vector<Face> faces;
    std::vector<Hinge> hinges;
    std::unique_ptr<TriangleSurface> broad, obstacleBroad;
    std::vector<Contact> constraints;
    void validate()
    {
        for (double c : {cfg.stretchCompliance, cfg.bendCompliance, cfg.contactCompliance})
            require(!std::isnan(c) && c >= 0, "invalid compliance");
        require(!std::isnan(cfg.attachmentCompliance) && cfg.attachmentCompliance >= 0,
                "invalid attachment compliance");
        require(std::isfinite(cfg.density) && cfg.density > 0 && std::isfinite(cfg.thickness) && cfg.thickness > 0,
                "invalid shell density/thickness");
        require(std::isfinite(cfg.damping) && cfg.damping >= 0 && std::isfinite(cfg.friction) && cfg.friction >= 0 &&
                    finite(cfg.gravity),
                "invalid shell force/damping");
        require(std::isfinite(cfg.restFilterDistance) && cfg.restFilterDistance >= 0,
                "invalid rest-neighborhood filter");
        require(!std::isnan(cfg.floor) && cfg.floor != INFINITY, "invalid floor");
        require(cfg.iterations > 0 && cfg.iterations <= 64 && cfg.substeps > 0 && cfg.substeps <= 32 &&
                    cfg.contactBudget > 0 && cfg.contactBudget <= 1048576,
                "invalid solver budget");
    }
    template <size_t N>
    void project(const std::array<uint32_t, N> &id, const std::array<Vec3, N> &g, double c, double compliance,
                 double &lambda, double h, bool unilateral = false)
    {
        if (!std::isfinite(compliance))
            return;
        double denom = 0;
        for (size_t k = 0; k < N; ++k)
            denom += w[id[k]] * norm2(g[k]);
        if (denom < 1e-25)
            return;
        double alpha = compliance / (h * h), dl = (-c - alpha * lambda) / (denom + alpha);
        if (unilateral)
            dl = std::max(0., lambda + dl) - lambda;
        lambda += dl;
        for (size_t k = 0; k < N; ++k)
            x[id[k]] = x[id[k]] + g[k] * float(w[id[k]] * dl);
    }
    std::array<Vec3, 4> points(const std::array<uint32_t, 4> &id, const std::vector<Vec3> &v) const
    {
        return {v[id[0]], v[id[1]], v[id[2]], v[id[3]]};
    }
    void membrane(Face &f, double h)
    {
        if (!(w[f.id[0]] + w[f.id[1]] + w[f.id[2]] > 0))
            return;
        for (int k = 0; k < 3; ++k)
        {
            Vec3 e = x[f.id[1]] - x[f.id[0]], v = x[f.id[2]] - x[f.id[0]];
            double a = f.rest.gram[0], b = f.rest.gram[1], c = f.rest.gram[3], d = std::sqrt(a * c), C;
            std::array<Vec3, 3> g;
            if (k == 0)
            {
                C = (norm2(e) - a) / (2 * a);
                g = {e * float(-1 / a), e * float(1 / a), {}};
            }
            else if (k == 1)
            {
                C = (norm2(v) - c) / (2 * c);
                g = {v * float(-1 / c), {}, v * float(1 / c)};
            }
            else
            {
                C = (dot(e, v) - b) / d;
                g = {(e + v) * float(-1 / d), v * float(1 / d), e * float(1 / d)};
            }
            project(f.id, g, C, cfg.stretchCompliance / f.rest.area, f.lambda[k], h);
        }
    }
    void bending(Hinge &b, double h)
    {
        double movable = 0;
        for (auto i : b.id)
            movable += w[i];
        if (movable == 0 || !std::isfinite(cfg.bendCompliance))
            return;
        auto v = evaluateHinge(points(b.id, x));
        if (!v.valid)
            return;
        for (auto &g : v.gradient)
            g = g * float(1 / b.dual);
        project(b.id, v.gradient, wrapped(v.angle - b.rest) / b.dual, cfg.bendCompliance / b.area, b.lambda, h);
    }
    // Both vertex/face and edge/edge features are needed: curvature alone cannot separate triangles.
    void feature(std::array<uint32_t, 4> id, bool edge, std::array<uint32_t, 5> key)
    {
        if (activeFeatures.contains(key))
            return;
        double movable = 0;
        for (auto i : id)
            movable += w[i];
        if (movable == 0)
            return;
        if (excludedRest.contains(key))
        {
            ++stats.restFiltered;
            return;
        }
        if (cfg.restFilterDistance > 0)
        {
            std::array<Vec3, 4> rest;
            for (int k = 0; k < 4; ++k)
                rest[k] = id[k] < output.size() ? restPositions[id[k]] : obstacleRest[id[k] - output.size()];
            if (mag((edge ? ee(rest) : vf(rest)).delta) < cfg.restFilterDistance)
            {
                if (excludedRest.size() < cfg.contactBudget * 4)
                    excludedRest.insert(key);
                ++stats.restFiltered;
                return;
            }
        }
        auto a = points(id, old), b = points(id, x);
        auto closest = [&](double t) {
            std::array<Vec3, 4> p;
            for (int i = 0; i < 4; ++i)
                p[i] = a[i] + (b[i] - a[i]) * float(t);
            return edge ? ee(p) : vf(p);
        };
        double speed = 0;
        if (edge)
            speed = std::max(mag(b[0] - a[0]), mag(b[1] - a[1])) + std::max(mag(b[2] - a[2]), mag(b[3] - a[3]));
        else
        {
            speed = mag(b[0] - a[0]);
            double v = 0;
            for (int i = 1; i < 4; ++i)
                v = std::max(v, mag(b[i] - a[i]));
            speed += v;
        }
        double t = 0;
        Closest hit;
        bool found = false;
        const double tolerance = std::max(1e-7, cfg.thickness * 1e-3);
        for (int iter = 0; iter < 96; ++iter)
        {
            hit = closest(t);
            double dist = mag(hit.delta);
            if (dist <= cfg.thickness + tolerance)
            {
                found = true;
                break;
            }
            if (speed < 1e-15)
                break;
            double step = (dist - cfg.thickness) / speed;
            if (t + step > 1)
                break;
            t += std::max(step * .9, 1e-12);
            if (iter == 95)
            {
                ++stats.conservativeLimits;
                return;
            }
        }
        if (!found)
            return;
        Vec3 n = mag(hit.delta) > 1e-12 ? hit.delta * float(1 / mag(hit.delta)) : Vec3{};
        if (norm2(n) < .5)
        {
            n = edge ? cross(a[1] - a[0], a[3] - a[2]) : cross(a[2] - a[1], a[3] - a[1]);
            if (norm2(n) < 1e-20)
                n = {0, 1, 0};
            else
                n = normalize(n);
            if (dot(n, closest(0).delta) < 0)
                n = -n;
        }
        if (constraints.size() == cfg.contactBudget)
        {
            stats.contactBudgetExceeded = true;
            return;
        }
        activeFeatures.insert(key);
        constraints.push_back({id, hit.coeff, n, 0});
        ++stats.contacts;
    }
    void gather()
    {
        for (size_t i = 0; i < output.size(); ++i)
            work[i].position = old[i];
        broad->update(work);
        broad->commit();
        for (size_t i = 0; i < output.size(); ++i)
            work[i].position = x[i];
        broad->update(work);
        std::unordered_set<std::array<uint32_t, 5>, KeyHash> seen;
        auto pairs = [&](const FacePairs &ps, bool external) {
            stats.contactBudgetExceeded |= ps.truncated;
            for (auto pair : ps.pairs)
            {
                std::array<uint32_t, 3> a, b;
                for (int k = 0; k < 3; ++k)
                {
                    a[k] = indices[3 * pair[0] + k];
                    b[k] = external ? uint32_t(output.size()) + obstacleIds[3 * pair[1] + k] : indices[3 * pair[1] + k];
                }
                if (external && obstacleSharedIds)
                {
                    bool shared = false;
                    for (auto x : a)
                        for (auto y : b)
                            shared |= x == y - output.size();
                    if (shared)
                        continue;
                }
                auto vertex = [&](uint32_t v, std::array<uint32_t, 3> f) {
                    auto sorted = f;
                    std::sort(sorted.begin(), sorted.end());
                    if (seen.insert({0, v, sorted[0], sorted[1], sorted[2]}).second)
                        feature({v, f[0], f[1], f[2]}, false, {0, v, sorted[0], sorted[1], sorted[2]});
                };
                for (int k = 0; k < 3; ++k)
                {
                    vertex(a[k], b);
                    vertex(b[k], a);
                }
                for (int k = 0; k < 3; ++k)
                    for (int j = 0; j < 3; ++j)
                    {
                        std::array<uint32_t, 2> e{a[k], a[(k + 1) % 3]}, f{b[j], b[(j + 1) % 3]};
                        std::sort(e.begin(), e.end());
                        std::sort(f.begin(), f.end());
                        if (e > f)
                            std::swap(e, f);
                        if (seen.insert({1, e[0], e[1], f[0], f[1]}).second)
                            feature({e[0], e[1], f[0], f[1]}, true, {1, e[0], e[1], f[0], f[1]});
                    }
                if (stats.contactBudgetExceeded)
                    break;
            }
        };
        if (cfg.selfCollision)
            pairs(broad->nearPairs(*broad, float(cfg.thickness * 1.01), cfg.contactBudget), false);
        if (obstacleBroad)
            pairs(broad->nearPairs(*obstacleBroad, float(cfg.thickness * 1.01), cfg.contactBudget, false), true);
    }
    void contact(Contact &c, double h)
    {
        Vec3 d{}, movement{};
        std::array<Vec3, 4> g;
        double denom = 0;
        for (int k = 0; k < 4; ++k)
        {
            d = d + x[c.id[k]] * float(c.coeff[k]);
            g[k] = c.n * float(c.coeff[k]);
            denom += w[c.id[k]] * c.coeff[k] * c.coeff[k];
        }
        project(c.id, g, dot(d, c.n) - cfg.thickness, cfg.contactCompliance, c.lambda, h, true);
        if (c.lambda <= 0 || denom < 1e-25 || cfg.friction == 0)
            return;
        for (int k = 0; k < 4; ++k)
            movement = movement + (x[c.id[k]] - old[c.id[k]]) * float(c.coeff[k]);
        Vec3 tangent = movement - c.n * dot(movement, c.n);
        double size = mag(tangent);
        if (size > 1e-15)
        {
            double amount = std::min(size / denom, cfg.friction * c.lambda);
            for (int k = 0; k < 4; ++k)
                x[c.id[k]] = x[c.id[k]] - tangent * float(w[c.id[k]] * c.coeff[k] * amount / size);
        }
    }
    void errors()
    {
        stats.membraneError = stats.curvatureError = stats.penetration = 0;
        for (auto &f : faces)
        {
            Vec3 e = x[f.id[1]] - x[f.id[0]], v = x[f.id[2]] - x[f.id[0]];
            stats.membraneError = std::max(
                {stats.membraneError, std::abs(norm2(e) / f.rest.gram[0] - 1), std::abs(norm2(v) / f.rest.gram[3] - 1),
                 std::abs((dot(e, v) - f.rest.gram[1]) / std::sqrt(f.rest.gram[0] * f.rest.gram[3]))});
        }
        for (auto &b : hinges)
        {
            auto h = evaluateHinge(points(b.id, x));
            if (h.valid)
                stats.curvatureError = std::max(stats.curvatureError, std::abs(wrapped(h.angle - b.rest) / b.dual));
        }
        for (auto &c : constraints)
        {
            Vec3 d{};
            for (int k = 0; k < 4; ++k)
                d = d + x[c.id[k]] * float(c.coeff[k]);
            stats.penetration = std::max(stats.penetration, std::max(0., cfg.thickness - dot(d, c.n)));
        }
        if (std::isfinite(cfg.floor))
            for (size_t i = 0; i < output.size(); ++i)
                if (w[i] > 0)
                    stats.penetration = std::max(stats.penetration, std::max(0., cfg.floor + cfg.thickness - x[i].y));
    }
};
ElasticSurface::ElasticSurface(std::span<const Vertex> v, std::span<const uint32_t> ids, ElasticConfig cfg)
    : impl(std::make_unique<Impl>())
{
    auto &p = *impl;
    p.cfg = cfg;
    p.validate();
    p.broad = std::make_unique<TriangleSurface>(v, ids);
    p.output.assign(v.begin(), v.end());
    p.work = p.output;
    p.indices.assign(ids.begin(), ids.end());
    p.baseInv.resize(v.size());
    p.mobility.assign(v.size(), 1);
    p.w.resize(v.size());
    std::map<std::pair<uint32_t, uint32_t>, std::vector<std::array<uint32_t, 3>>> edges;
    for (size_t i = 0; i < ids.size(); i += 3)
    {
        std::array<uint32_t, 3> f{ids[i], ids[i + 1], ids[i + 2]};
        auto m = measure({v[f[0]].position, v[f[1]].position, v[f[2]].position});
        if (!m.nondegenerate)
        {
            ++p.stats.skippedFaces;
            continue;
        }
        p.faces.push_back({f, m, {}});
        for (auto k : f)
            p.baseInv[k] += cfg.density * m.area / 3;
        for (int k = 0; k < 3; ++k)
        {
            uint32_t a = f[k], b = f[(k + 1) % 3];
            edges[std::minmax(a, b)].push_back({a, b, f[(k + 2) % 3]});
        }
    }
    for (auto &[edge, fan] : edges)
    {
        require(fan.size() <= 2, "elastic shell requires manifold edges; split nonmanifold topology explicitly");
        if (fan.size() == 1)
        {
            ++p.stats.boundaryEdges;
            continue;
        }
        require(fan[0][0] == fan[1][1] && fan[0][1] == fan[1][0], "elastic shell faces must have consistent winding");
        std::array<uint32_t, 4> h{fan[0][0], fan[0][1], fan[0][2], fan[1][2]};
        std::array<Vec3, 4> points{v[h[0]].position, v[h[1]].position, v[h[2]].position, v[h[3]].position};
        auto bend = evaluateHinge(points);
        if (!bend.valid)
            continue;
        double L = mag(points[1] - points[0]),
               area = measure({points[0], points[1], points[2]}).area + measure({points[1], points[0], points[3]}).area;
        double dual = 2 * area / (3 * L);
        p.hinges.push_back({h, bend.angle, dual, L * dual, 0});
    }
    p.stats.membraneFaces = p.faces.size();
    p.stats.hinges = p.hinges.size();
    for (size_t i = 0; i < v.size(); ++i)
        p.w[i] = p.baseInv[i] = p.baseInv[i] > 1e-20 ? 1 / p.baseInv[i] : 0;
    for (auto &a : v)
        p.restPositions.push_back(a.position);
    reset(v);
}
ElasticSurface::~ElasticSurface() = default;
void ElasticSurface::setMobility(std::span<const float> m)
{
    auto &p = *impl;
    require(m.size() == p.output.size(), "mobility count mismatch");
    for (float x : m)
        require(std::isfinite(x) && x >= 0 && x <= 1, "mobility outside [0,1]");
    p.mobility.assign(m.begin(), m.end());
    for (size_t i = 0; i < m.size(); ++i)
        p.w[i] = p.baseInv[i] * m[i];
}
void ElasticSurface::reset(std::span<const Vertex> v)
{
    auto &p = *impl;
    require(v.size() == p.output.size(), "elastic reset count mismatch");
    for (auto &a : v)
        require(finite(a.position), "nonfinite elastic reset");
    p.output.assign(v.begin(), v.end());
    p.x.resize(v.size());
    p.previousTargets.resize(v.size());
    p.targets.resize(v.size());
    p.velocity.assign(v.size(), {});
    for (size_t i = 0; i < v.size(); ++i)
        p.x[i] = p.previousTargets[i] = p.targets[i] = v[i].position;
    p.old = p.x;
    p.constraints.clear();
    p.obstaclePrevious = p.obstacle;
}
void ElasticSurface::setVelocities(std::span<const Vec3> v)
{
    auto &p = *impl;
    require(v.size() == p.velocity.size(), "velocity count mismatch");
    for (auto x : v)
        require(finite(x), "nonfinite elastic velocity");
    p.velocity.assign(v.begin(), v.end());
}
void ElasticSurface::setObstacle(std::span<const Vertex> v, std::span<const uint32_t> ids, bool sharedIds)
{
    auto &p = *impl;
    if (v.empty() && ids.empty())
    {
        p.obstacle.clear();
        p.obstaclePrevious.clear();
        p.obstacleIds.clear();
        p.obstacleBroad.reset();
        return;
    }
    require(!sharedIds || v.size() == p.output.size(), "shared obstacle topology vertex mismatch");
    p.obstacleSharedIds = sharedIds;
    bool same =
        v.size() == p.obstacle.size() && std::equal(ids.begin(), ids.end(), p.obstacleIds.begin(), p.obstacleIds.end());
    if (!same)
    {
        p.excludedRest.clear();
        p.obstacleBroad = std::make_unique<TriangleSurface>(v, ids);
        p.obstacleIds.assign(ids.begin(), ids.end());
        p.obstaclePrevious.assign(v.begin(), v.end());
        p.obstacleRest.clear();
        for (auto &a : v)
            p.obstacleRest.push_back(a.position);
    }
    for (auto &a : v)
        require(finite(a.position), "nonfinite obstacle");
    p.obstacle.assign(v.begin(), v.end());
}
void ElasticSurface::step(double dt, std::span<const Vertex> target)
{
    auto &p = *impl;
    require(std::isfinite(dt) && dt >= 0 && dt <= .1, "elastic dt outside [0,.1]");
    require(target.size() == p.output.size(), "elastic target count mismatch");
    for (auto &v : target)
        require(finite(v.position), "nonfinite elastic target");
    if (dt == 0)
        return;
    size_t n = p.output.size(), size = n + p.obstacle.size();
    p.x.resize(size);
    p.old.resize(size);
    p.w.resize(size, 0);
    p.stats.contacts = p.stats.conservativeLimits = p.stats.restFiltered = 0;
    p.stats.contactBudgetExceeded = false;
    double h = dt / p.cfg.substeps;
    std::vector<std::array<double, 3>> attachment(n);
    for (unsigned s = 0; s < p.cfg.substeps; ++s)
    {
        p.old = p.x;
        double a0 = double(s) / p.cfg.substeps, a1 = double(s + 1) / p.cfg.substeps;
        for (size_t i = 0; i < n; ++i)
        {
            p.targets[i] = p.previousTargets[i] + (target[i].position - p.previousTargets[i]) * float(a1);
            if (p.w[i] > 0)
                p.x[i] = p.x[i] + p.velocity[i] * float(h) + p.cfg.gravity * float(h * h);
            else
                p.x[i] = p.targets[i];
        }
        if (p.obstacleBroad)
        {
            auto vertices = p.obstacle;
            for (size_t i = 0; i < p.obstacle.size(); ++i)
            {
                Vec3 d = p.obstacle[i].position - p.obstaclePrevious[i].position;
                p.old[n + i] = vertices[i].position = p.obstaclePrevious[i].position + d * float(a0);
                p.x[n + i] = p.obstaclePrevious[i].position + d * float(a1);
            }
            p.obstacleBroad->update(vertices);
            p.obstacleBroad->commit();
            for (size_t i = 0; i < vertices.size(); ++i)
                vertices[i].position = p.x[n + i];
            p.obstacleBroad->update(vertices);
        }
        for (auto &f : p.faces)
            f.lambda = {};
        for (auto &b : p.hinges)
            b.lambda = 0;
        std::fill(attachment.begin(), attachment.end(), std::array<double, 3>{});
        p.constraints.clear();
        p.activeFeatures.clear();
        for (unsigned iter = 0; iter < p.cfg.iterations; ++iter)
        {
            for (auto &f : p.faces)
                p.membrane(f, h);
            for (auto &b : p.hinges)
                p.bending(b, h);
            for (size_t i = 0; i < n; ++i)
            {
                if (p.w[i] == 0)
                {
                    p.x[i] = p.targets[i];
                    continue;
                }
                for (int k = 0; k < 3; ++k)
                {
                    Vec3 axis = k == 0 ? Vec3{1, 0, 0} : k == 1 ? Vec3{0, 1, 0} : Vec3{0, 0, 1};
                    p.project(std::array<uint32_t, 1>{uint32_t(i)}, std::array<Vec3, 1>{axis},
                              dot(p.x[i] - p.targets[i], axis), p.cfg.attachmentCompliance, attachment[i][k], h);
                }
            }
            // Append new features after corrections, preserving existing multipliers.
            if (p.cfg.selfCollision || p.obstacleBroad)
                p.gather();
            for (auto &c : p.constraints)
                p.contact(c, h);
            for (size_t i = 0; i < n; ++i)
                if (p.w[i] > 0 && std::isfinite(p.cfg.floor))
                    p.x[i].y = std::max(p.x[i].y, float(p.cfg.floor + p.cfg.thickness));
        }
        for (size_t i = 0; i < n; ++i)
        {
            require(finite(p.x[i]), "elastic solve became nonfinite");
            p.velocity[i] = (p.x[i] - p.old[i]) * float(std::exp(-p.cfg.damping * h) / h);
        }
    }
    p.errors();
    std::vector<Vec3> normals(n);
    for (size_t i = 0; i < p.indices.size(); i += 3)
    {
        auto a = p.indices[i], b = p.indices[i + 1], c = p.indices[i + 2];
        auto normal = cross(p.x[b] - p.x[a], p.x[c] - p.x[a]);
        normals[a] = normals[a] + normal;
        normals[b] = normals[b] + normal;
        normals[c] = normals[c] + normal;
    }
    for (size_t i = 0; i < n; ++i)
    {
        p.output[i] = target[i];
        p.output[i].position = p.x[i];
        if (p.mobility[i] > 0 && norm2(normals[i]) > 1e-20)
        {
            auto normal = normalize(normals[i]);
            if (dot(normal, target[i].normal) < 0)
                normal = -normal;
            p.output[i].normal = normal;
        }
        p.previousTargets[i] = target[i].position;
    }
    p.obstaclePrevious = p.obstacle;
}
const std::vector<Vertex> &ElasticSurface::vertices() const
{
    return impl->output;
}
const ElasticStats &ElasticSurface::statistics() const
{
    return impl->stats;
}
ElasticOptions::ElasticOptions()
{
    config.attachmentCompliance = 1e-6;
    config.floor = 0;
    config.iterations = 4;
    config.restFilterDistance = .004;
}
bool ElasticOptions::parse(const std::string &a)
{
    if (a == "--elastic")
    {
        enabled = true;
        return true;
    }
    if (a == "--elastic-report")
    {
        report = true;
        return true;
    }
    auto number = [&](size_t prefix) {
        size_t used = 0;
        double v = std::stod(a.substr(prefix), &used);
        require(used == a.size() - prefix, "invalid elastic numeric argument");
        return v;
    };
    if (a.rfind("--elastic=", 0) == 0)
    {
        auto n = number(10);
        require(n == 0 || n == 1, "elastic boolean must be 0/1");
        enabled = n == 1;
    }
    else if (a.rfind("--elastic-material=", 0) == 0)
    {
        auto n = number(19);
        require(n >= 0 && n <= INT32_MAX && n == std::floor(n), "invalid elastic material");
        material = int(n);
        enabled = true;
    }
    else if (a.rfind("--elastic-bend=", 0) == 0)
        config.bendCompliance = number(15);
    else if (a.rfind("--elastic-stretch=", 0) == 0)
        config.stretchCompliance = number(18);
    else if (a.rfind("--elastic-attachment=", 0) == 0)
        config.attachmentCompliance = number(21);
    else if (a.rfind("--elastic-thickness=", 0) == 0)
        config.thickness = number(20);
    else if (a.rfind("--elastic-rest-filter=", 0) == 0)
        config.restFilterDistance = number(22);
    else if (a.rfind("--elastic-self=", 0) == 0)
    {
        auto n = number(15);
        require(n == 0 || n == 1, "elastic self boolean must be 0/1");
        config.selfCollision = n == 1;
    }
    else
        return false;
    return true;
}
} // namespace rme::physics::tmamts
