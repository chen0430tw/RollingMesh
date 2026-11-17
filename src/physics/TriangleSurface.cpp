#include "rme/physics/TriangleSurface.hpp"
#include <algorithm>
#include <cmath>
#include <functional>
#include <map>
#include <numeric>
#include <stdexcept>
namespace rme::physics::tmamts
{
namespace
{
struct D
{
    double x = 0, y = 0, z = 0;
    D() = default;
    D(double a, double b, double c) : x(a), y(b), z(c)
    {
    }
    D(Vec3 v) : x(v.x), y(v.y), z(v.z)
    {
    }
    D operator+(D b) const
    {
        return {x + b.x, y + b.y, z + b.z};
    }
    D operator-(D b) const
    {
        return {x - b.x, y - b.y, z - b.z};
    }
    D operator*(double s) const
    {
        return {x * s, y * s, z * s};
    }
    double at(int a) const
    {
        return a == 0 ? x : (a == 1 ? y : z);
    }
    Vec3 out() const
    {
        return {float(x), float(y), float(z)};
    }
};
double dotd(D a, D b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z;
}
D crossd(D a, D b)
{
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
double norm(D a)
{
    return std::sqrt(dotd(a, a));
}
D unit(D a)
{
    double n = norm(a);
    return n > 1e-30 ? a * (1 / n) : D{0, 1, 0};
}
void require(bool v, const char *m)
{
    if (!v)
        throw std::invalid_argument(m);
}
using Tri = std::array<D, 3>;
Tri convert(const std::array<Vec3, 3> &t)
{
    return {D(t[0]), D(t[1]), D(t[2])};
}
struct Closest
{
    D point;
    std::array<double, 3> bary{1, 0, 0};
};
Closest closest(D p, const Tri &t)
{
    D e = t[1] - t[0], f = t[2] - t[0], v = p - t[0];
    double g00 = dotd(e, e), g01 = dotd(e, f), g11 = dotd(f, f), det = g00 * g11 - g01 * g01;
    if (det > 1e-12 * g00 * g11 && g00 > 0 && g11 > 0)
    {
        double u = (dotd(v, e) * g11 - dotd(v, f) * g01) / det, w = (dotd(v, f) * g00 - dotd(v, e) * g01) / det;
        if (u >= 0 && w >= 0 && u + w <= 1)
            return {t[0] + e * u + f * w, {1 - u - w, u, w}};
    }
    Closest best{t[0]};
    double distance = dotd(p - t[0], p - t[0]);
    for (int i = 0; i < 3; ++i)
    {
        int j = (i + 1) % 3;
        D edge = t[j] - t[i];
        double den = dotd(edge, edge), u = den > 1e-30 ? std::clamp(dotd(p - t[i], edge) / den, 0., 1.) : 0;
        D q = t[i] + edge * u;
        double d = dotd(p - q, p - q);
        if (d < distance)
        {
            distance = d;
            best.point = q;
            best.bary = {0, 0, 0};
            best.bary[i] = 1 - u;
            best.bary[j] = u;
        }
    }
    return best;
}
std::pair<D, D> segments(D p, D q, D r, D s)
{
    D u = q - p, v = s - r, w = p - r;
    double a = dotd(u, u), b = dotd(u, v), c = dotd(v, v), d = dotd(u, w), e = dotd(v, w), x = 0, y = 0;
    if (a <= 1e-30 && c <= 1e-30)
        return {p, r};
    if (a <= 1e-30)
        y = std::clamp(e / c, 0., 1.);
    else if (c <= 1e-30)
        x = std::clamp(-d / a, 0., 1.);
    else
    {
        double den = a * c - b * b;
        if (den > 1e-24 * a * c)
            x = std::clamp((b * e - c * d) / den, 0., 1.);
        y = (b * x + e) / c;
        if (y < 0)
        {
            y = 0;
            x = std::clamp(-d / a, 0., 1.);
        }
        else if (y > 1)
        {
            y = 1;
            x = std::clamp((b - d) / a, 0., 1.);
        }
    }
    return {p + u * x, r + v * y};
}
bool separated(const Tri &a, const Tri &b, D axis, double eps)
{
    double n = norm(axis);
    if (n < 1e-25)
        return false;
    axis = axis * (1 / n);
    double loA = dotd(a[0], axis), hiA = loA, loB = dotd(b[0], axis), hiB = loB;
    for (int i = 1; i < 3; ++i)
    {
        double x = dotd(a[i], axis), y = dotd(b[i], axis);
        loA = std::min(loA, x);
        hiA = std::max(hiA, x);
        loB = std::min(loB, y);
        hiB = std::max(hiB, y);
    }
    return hiA < loB - eps || hiB < loA - eps;
}
bool rayBounds(D p, D end, const BvhNode &node, double radius, double upper)
{
    double lo = 0, hi = upper;
    for (int a = 0; a < 3; ++a)
    {
        double mn = node.minimum[a] - radius, mx = node.maximum[a] + radius, d = end.at(a) - p.at(a), v = p.at(a);
        if (std::abs(d) < 1e-20)
        {
            if (v < mn || v > mx)
                return false;
        }
        else
        {
            double t0 = (mn - v) / d, t1 = (mx - v) / d;
            if (t0 > t1)
                std::swap(t0, t1);
            lo = std::max(lo, t0);
            hi = std::min(hi, t1);
            if (lo > hi)
                return false;
        }
    }
    return true;
}
Tri sample(const MotionTriangle &t, double alpha)
{
    Tri out;
    for (int i = 0; i < 3; ++i)
        out[i] = D{t.previous[i][0], t.previous[i][1], t.previous[i][2]} * (1 - alpha) +
                 D{t.current[i][0], t.current[i][1], t.current[i][2]} * alpha;
    return out;
}
D baryPoint(const Tri &t, const std::array<double, 3> &b)
{
    return t[0] * b[0] + t[1] * b[1] + t[2] * b[2];
}
D transport(D normal, const Tri &from, const Tri &to)
{
    D u = from[1] - from[0], w = crossd(u, from[2] - from[0]), u1 = to[1] - to[0], w1 = crossd(u1, to[2] - to[0]);
    if (norm(u) < 1e-15 || norm(w) < 1e-15 || norm(u1) < 1e-15 || norm(w1) < 1e-15)
        return normal;
    u = unit(u);
    w = unit(w);
    D v = crossd(w, u);
    u1 = unit(u1);
    w1 = unit(w1);
    D v1 = crossd(w1, u1);
    return unit(u1 * dotd(normal, u) + v1 * dotd(normal, v) + w1 * dotd(normal, w));
}
double staticSphereTime(D start, D end, const Tri &tri, double radius, double upper)
{
    double best = upper + 1, tolerance = std::max(2e-6, radius * .001);
    if (norm(start - closest(start, tri).point) <= radius + tolerance)
        return 0;
    D velocity = end - start, face = crossd(tri[1] - tri[0], tri[2] - tri[0]);
    auto accept = [&](double t) {
        if (t < 0 || t > upper || t >= best)
            return;
        D point = start + velocity * t;
        if (norm(point - closest(point, tri).point) <= radius + tolerance)
            best = t;
    };
    if (norm(face) > 1e-20)
    {
        face = unit(face);
        double d = dotd(start - tri[0], face), v = dotd(velocity, face);
        if (std::abs(v) > 1e-20)
        {
            accept((radius - d) / v);
            accept((-radius - d) / v);
        }
    }
    for (int i = 0; i < 3; ++i)
    {
        D a = tri[i], edge = tri[(i + 1) % 3] - a, w = start - a;
        double ee = dotd(edge, edge);
        if (ee > 1e-24)
        {
            D m = w - edge * (dotd(w, edge) / ee), n = velocity - edge * (dotd(velocity, edge) / ee);
            double nn = dotd(n, n);
            if (nn > 1e-24)
            {
                double center = -dotd(m, n) / nn;
                D nearest = m + n * center;
                double gap = radius * radius - dotd(nearest, nearest);
                if (gap >= 0)
                {
                    double t = center - std::sqrt(gap / nn);
                    double u = dotd(start + velocity * t - a, edge) / ee;
                    if (u >= 0 && u <= 1)
                        accept(t);
                }
            }
        }
        double vv = dotd(velocity, velocity);
        if (vv > 1e-24)
        {
            double center = -dotd(w, velocity) / vv;
            D nearest = w + velocity * center;
            double gap = radius * radius - dotd(nearest, nearest);
            if (gap >= 0)
                accept(center - std::sqrt(gap / vv));
        }
    }
    return best;
}
SphereContact sweepTriangle(D start, D end, double radius, const MotionTriangle &t, double alpha0, double alpha1,
                            double upper, uint32_t id)
{
    Tri a = sample(t, alpha0), b = sample(t, alpha1);
    double bound = norm(end - start);
    for (int i = 0; i < 3; ++i)
        bound = std::max(bound, norm(end - start) + norm(b[i] - a[i]));
    double time = 0, tolerance = std::max(2e-6, radius * .001);
    Closest q;
    Tri pose = a;
    D point = start;
    bool limited = false;
    D translation = b[0] - a[0];
    bool translating = norm((b[1] - a[1]) - translation) <= 1e-8 && norm((b[2] - a[2]) - translation) <= 1e-8;
    if (translating)
    {
        time = staticSphereTime(start, end - translation, a, radius, upper);
        if (time > upper)
            return {};
        for (int k = 0; k < 3; ++k)
            pose[k] = a[k] * (1 - time) + b[k] * time;
        point = start + (end - start) * time;
        q = closest(point, pose);
    }
    if (!translating)
        for (int iteration = 0;; ++iteration)
        {
            for (int k = 0; k < 3; ++k)
                pose[k] = a[k] * (1 - time) + b[k] * time;
            point = start + (end - start) * time;
            q = closest(point, pose);
            double distance = norm(point - q.point);
            if (distance <= radius + tolerance)
                break;
            if (time >= upper || bound < 1e-20)
                return {};
            if (iteration >= 95)
            {
                limited = true;
                break;
            }
            double advance = (distance - radius) * .9 / bound;
            if (time + advance > upper)
                return {};
            if (time + advance == time)
            {
                limited = true;
                break;
            }
            time += advance;
        }
    D motion = baryPoint(b, q.bary) - baryPoint(a, q.bary), normal = point - q.point;
    if (std::min({q.bary[0], q.bary[1], q.bary[2]}) > 1e-5)
    {
        D face = crossd(pose[1] - pose[0], pose[2] - pose[0]);
        if (norm(face) > 1e-15)
        {
            double side = dotd(normal, face);
            if (std::abs(side) < 1e-20)
                side = -dotd(end - start - motion, face);
            normal = face * (side < 0 ? -1. : 1.);
        }
    }
    if (norm(normal) < 1e-12)
    {
        normal = crossd(pose[1] - pose[0], pose[2] - pose[0]);
        if (norm(normal) < 1e-15)
            normal = (end - start - motion) * -1;
        if (dotd(normal, end - start - motion) > 0)
            normal = normal * -1;
    }
    normal = unit(normal);
    SphereContact out;
    out.hit = true;
    out.limited = limited;
    out.time = float(time);
    out.triangle = id;
    out.normal = normal.out();
    out.endNormal = transport(normal, pose, b).out();
    out.point = q.point.out();
    out.endPoint = baryPoint(b, q.bary).out();
    out.displacement = motion.out();
    return out;
}
bool boundsOverlap(const BvhNode &a, const BvhNode &b)
{
    for (int k = 0; k < 3; ++k)
        if (a.maximum[k] < b.minimum[k] - 1e-6f || b.maximum[k] < a.minimum[k] - 1e-6f)
            return false;
    return true;
}
} // namespace
Metric measure(const std::array<Vec3, 3> &vertices)
{
    for (auto p : vertices)
        for (float v : {p.x, p.y, p.z})
            require(std::isfinite(v), "nonfinite triangle metric");
    auto t = convert(vertices);
    D e = t[1] - t[0], f = t[2] - t[0], n = crossd(e, f);
    double a = dotd(e, e), b = dotd(e, f), c = dotd(f, f), det = dotd(n, n);
    Metric m;
    m.gram = {a, b, b, c};
    m.area = .5 * std::sqrt(det);
    m.nondegenerate = a > 0 && c > 0 && det > 1e-12 * a * c;
    if (det > 0)
        m.normal = unit(n).out();
    return m;
}
std::optional<TriangleContact> intersect(const std::array<Vec3, 3> &av, const std::array<Vec3, 3> &bv, double tolerance)
{
    require(std::isfinite(tolerance) && tolerance >= 0, "invalid triangle tolerance");
    Tri a = convert(av), b = convert(bv);
    for (auto &t : {a, b})
        for (auto p : t)
            require(std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z), "nonfinite triangle");
    D ea[3], eb[3];
    double scale = 1;
    for (int i = 0; i < 3; ++i)
    {
        ea[i] = a[(i + 1) % 3] - a[i];
        eb[i] = b[(i + 1) % 3] - b[i];
        scale = std::max({scale, norm(ea[i]), norm(eb[i])});
    }
    double eps = tolerance * scale;
    D na = crossd(ea[0], a[2] - a[0]), nb = crossd(eb[0], b[2] - b[0]);
    if (norm(na) < 1e-12 * scale * scale || norm(nb) < 1e-12 * scale * scale)
    {
        auto segmentFace = [&](const Tri &x, const Tri &y, D n) -> std::optional<TriangleContact> {
            if (norm(n) <= 1e-25)
                return {};
            n = unit(n);
            for (int i = 0; i < 3; ++i)
            {
                D p = x[i], q = x[(i + 1) % 3];
                double a0 = dotd(p - y[0], n), a1 = dotd(q - y[0], n);
                if (a0 * a1 < 0)
                {
                    D point = p + (q - p) * (a0 / (a0 - a1));
                    if (norm(point - closest(point, y).point) <= eps)
                        return TriangleContact{point.out(), n.out(), 0};
                }
            }
            return {};
        };
        if (auto hit = segmentFace(a, b, nb))
            return hit;
        if (auto hit = segmentFace(b, a, na))
            return hit;
        for (int i = 0; i < 3; ++i)
        {
            auto x = closest(a[i], b), y = closest(b[i], a);
            if (norm(a[i] - x.point) <= eps)
                return TriangleContact{((a[i] + x.point) * .5).out(), unit(norm(nb) > 0 ? nb : na).out(), 0};
            if (norm(b[i] - y.point) <= eps)
                return TriangleContact{((b[i] + y.point) * .5).out(), unit(norm(na) > 0 ? na : nb).out(), 0};
            for (int j = 0; j < 3; ++j)
            {
                auto q = segments(a[i], a[(i + 1) % 3], b[j], b[(j + 1) % 3]);
                if (norm(q.first - q.second) <= eps)
                    return TriangleContact{((q.first + q.second) * .5).out(), unit(norm(na) > 0 ? na : nb).out(), 0};
            }
        }
        return {};
    }
    if (separated(a, b, na, eps) || separated(a, b, nb, eps))
        return {};
    for (auto e : ea)
    {
        if (separated(a, b, crossd(na, e), eps))
            return {};
        for (auto f : eb)
            if (separated(a, b, crossd(e, f), eps))
                return {};
    }
    for (auto f : eb)
        if (separated(a, b, crossd(nb, f), eps))
            return {};
    na = unit(na);
    nb = unit(nb);
    bool coplanar = norm(crossd(na, nb)) < 1e-7;
    for (auto p : b)
        coplanar &= std::abs(dotd(p - a[0], na)) <= eps;
    if (coplanar)
    {
        std::vector<D> polygon{a[0], a[1], a[2]};
        for (int edge = 0; edge < 3 && !polygon.empty(); ++edge)
        {
            D p = b[edge], e = eb[edge];
            double threshold = eps * norm(e);
            std::vector<D> clipped;
            D previous = polygon.back();
            double ps = dotd(crossd(e, previous - p), nb);
            for (auto current : polygon)
            {
                double cs = dotd(crossd(e, current - p), nb);
                bool in = cs >= -threshold, pin = ps >= -threshold;
                if (in != pin)
                {
                    double den = ps - cs;
                    if (std::abs(den) > 1e-30)
                        clipped.push_back(previous + (current - previous) * (ps / den));
                }
                if (in)
                    clipped.push_back(current);
                previous = current;
                ps = cs;
            }
            polygon = std::move(clipped);
        }
        if (polygon.empty())
            return {};
        double area = 0;
        D center;
        for (size_t i = 1; i + 1 < polygon.size(); ++i)
        {
            double w = .5 * norm(crossd(polygon[i] - polygon[0], polygon[i + 1] - polygon[0]));
            area += w;
            center = center + (polygon[0] + polygon[i] + polygon[i + 1]) * (w / 3);
        }
        if (area > 1e-30)
            center = center * (1 / area);
        else
        {
            for (auto p : polygon)
                center = center + p;
            center = center * (1. / polygon.size());
        }
        return TriangleContact{center.out(), na.out(), area};
    }
    std::vector<D> points;
    auto edges = [&](const Tri &x, const Tri &y, D n) {
        for (int i = 0; i < 3; ++i)
        {
            D p = x[i], q = x[(i + 1) % 3];
            double s = dotd(p - y[0], n), t = dotd(q - y[0], n);
            if (std::abs(s) <= eps && norm(p - closest(p, y).point) <= eps)
                points.push_back(p);
            if (s * t < 0)
            {
                D hit = p + (q - p) * (s / (s - t));
                if (norm(hit - closest(hit, y).point) <= eps)
                    points.push_back(hit);
            }
        }
    };
    edges(a, b, nb);
    edges(b, a, na);
    D center;
    if (points.empty())
        center = (closest(a[0], b).point + closest(b[0], a).point) * .5;
    else
    {
        for (auto p : points)
            center = center + p;
        center = center * (1. / points.size());
    }
    return TriangleContact{center.out(), na.out(), 0};
}
struct TriangleSurface::Impl
{
    std::vector<Vec3> rest, previous, current;
    std::vector<uint32_t> indices, order;
    std::vector<FaceMetric> metrics;
    SparseAdjacency adjacency;
    std::vector<MotionTriangle> triangles;
    std::vector<BvhNode> nodes;
    bool motionDirty = false;
    std::array<Vec3, 3> face(uint32_t i, const std::vector<Vec3> &positions) const
    {
        return {positions[indices[i * 3]], positions[indices[i * 3 + 1]], positions[indices[i * 3 + 2]]};
    }
    void refit()
    {
        for (size_t i = 0; i < order.size(); ++i)
        {
            uint32_t id = order[i];
            auto &t = triangles[i];
            for (int k = 0; k < 3; ++k)
            {
                auto a = previous[indices[id * 3 + k]], b = current[indices[id * 3 + k]];
                t.previous[k] = {a.x, a.y, a.z, float(id)};
                t.current[k] = {b.x, b.y, b.z, 0};
            }
            auto &m = metrics[id];
            t.restGram = {float(m.rest.gram[0]), float(m.rest.gram[1]), float(m.rest.gram[3]), float(m.rest.area)};
            t.currentGram = {float(m.current.gram[0]), float(m.current.gram[1]), float(m.current.gram[3]),
                             m.areaRatio ? float(*m.areaRatio) : 0};
        }
        for (size_t n = nodes.size(); n-- > 0;)
        {
            auto &b = nodes[n];
            b.minimum = {INFINITY, INFINITY, INFINITY, 0};
            b.maximum = {-INFINITY, -INFINITY, -INFINITY, 0};
            auto include = [&](const std::array<float, 4> &a) {
                for (int k = 0; k < 3; ++k)
                {
                    b.minimum[k] = std::min(b.minimum[k], a[k]);
                    b.maximum[k] = std::max(b.maximum[k], a[k]);
                }
            };
            if (b.meta[1])
            {
                for (uint32_t i = b.meta[0]; i < b.meta[0] + b.meta[1]; ++i)
                    for (int k = 0; k < 3; ++k)
                    {
                        include(triangles[i].previous[k]);
                        include(triangles[i].current[k]);
                    }
            }
            else
            {
                include(nodes[n + 1].minimum);
                include(nodes[n + 1].maximum);
                include(nodes[b.meta[3]].minimum);
                include(nodes[b.meta[3]].maximum);
            }
        }
    }
    void coupling()
    {
        for (size_t i = 0; i < metrics.size(); ++i)
            for (uint32_t k = adjacency.offsets[i]; k < adjacency.offsets[i + 1]; ++k)
                adjacency.areaCoupling[k] =
                    adjacency.weights[k] *
                    std::sqrt(metrics[i].current.area * metrics[adjacency.neighbors[k]].current.area);
    }
};
TriangleSurface::TriangleSurface(std::span<const Vertex> vertices, std::span<const uint32_t> indices)
    : impl(std::make_unique<Impl>())
{
    require(!vertices.empty() && !indices.empty() && indices.size() % 3 == 0 && indices.size() / 3 <= 1048576,
            "invalid surface topology/triangle budget");
    auto &p = *impl;
    p.indices.assign(indices.begin(), indices.end());
    for (auto i : indices)
        require(i < vertices.size(), "surface index out of range");
    p.current.resize(vertices.size());
    p.previous.resize(vertices.size());
    p.rest.resize(vertices.size());
    for (size_t i = 0; i < vertices.size(); ++i)
    {
        auto v = vertices[i].position;
        for (float x : {v.x, v.y, v.z})
            require(std::isfinite(x) && std::abs(x) <= 1e6, "nonfinite/out-of-range surface vertex");
        p.current[i] = p.previous[i] = p.rest[i] = v;
    }
    uint32_t count = uint32_t(indices.size() / 3);
    p.metrics.resize(count);
    p.order.resize(count);
    p.triangles.resize(count);
    std::iota(p.order.begin(), p.order.end(), 0);
    for (uint32_t i = 0; i < count; ++i)
        p.metrics[i].rest = measure(p.face(i, p.rest));
    std::map<std::pair<uint32_t, uint32_t>, std::vector<uint32_t>> edges;
    for (uint32_t i = 0; i < count; ++i)
        for (int k = 0; k < 3; ++k)
        {
            auto a = indices[i * 3 + k], b = indices[i * 3 + (k + 1) % 3];
            if (a != b)
                edges[std::minmax(a, b)].push_back(i);
        }
    std::vector<std::vector<uint32_t>> neighbors(count);
    for (auto &[edge, faces] : edges)
    {
        std::sort(faces.begin(), faces.end());
        faces.erase(std::unique(faces.begin(), faces.end()), faces.end());
        require(faces.size() <= 64, "nonmanifold surface edge fan exceeds 64");
        for (auto a : faces)
            for (auto b : faces)
                if (a != b)
                    neighbors[a].push_back(b);
    }
    p.adjacency.offsets.push_back(0);
    for (auto &n : neighbors)
    {
        std::sort(n.begin(), n.end());
        n.erase(std::unique(n.begin(), n.end()), n.end());
        p.adjacency.neighbors.insert(p.adjacency.neighbors.end(), n.begin(), n.end());
        p.adjacency.offsets.push_back(uint32_t(p.adjacency.neighbors.size()));
    }
    p.adjacency.weights.assign(p.adjacency.neighbors.size(), 1);
    p.adjacency.areaCoupling.resize(p.adjacency.neighbors.size());
    std::function<uint32_t(uint32_t, uint32_t)> build = [&](uint32_t first, uint32_t size) {
        uint32_t index = uint32_t(p.nodes.size());
        p.nodes.emplace_back();
        if (size <= 4)
        {
            p.nodes[index].meta = {first, size, index + 1, 0};
            return index;
        }
        D lo{INFINITY, INFINITY, INFINITY}, hi{-INFINITY, -INFINITY, -INFINITY};
        auto centroid = [&](uint32_t id) {
            auto f = p.face(id, p.current);
            return (D(f[0]) + D(f[1]) + D(f[2])) * (1. / 3);
        };
        for (uint32_t i = first; i < first + size; ++i)
        {
            D c = centroid(p.order[i]);
            lo = {std::min(lo.x, c.x), std::min(lo.y, c.y), std::min(lo.z, c.z)};
            hi = {std::max(hi.x, c.x), std::max(hi.y, c.y), std::max(hi.z, c.z)};
        }
        D extent = hi - lo;
        int axis = extent.y > extent.x ? 1 : 0;
        if (extent.z > extent.at(axis))
            axis = 2;
        uint32_t middle = first + size / 2;
        std::nth_element(p.order.begin() + first, p.order.begin() + middle, p.order.begin() + first + size,
                         [&](uint32_t a, uint32_t b) {
                             double x = centroid(a).at(axis), y = centroid(b).at(axis);
                             return x < y || (x == y && a < b);
                         });
        build(first, size / 2);
        uint32_t right = build(middle, size - size / 2);
        p.nodes[index].meta = {0, 0, uint32_t(p.nodes.size()), right};
        return index;
    };
    build(0, count);
    update(vertices);
}
TriangleSurface::~TriangleSurface() = default;
void TriangleSurface::update(std::span<const Vertex> vertices)
{
    auto &p = *impl;
    require(vertices.size() == p.current.size(), "surface vertex count changed");
    for (auto &v : vertices)
        for (float x : {v.position.x, v.position.y, v.position.z})
            require(std::isfinite(x) && std::abs(x) <= 1e6, "nonfinite/out-of-range surface vertex");
    for (size_t i = 0; i < vertices.size(); ++i)
        p.current[i] = vertices[i].position;
    for (uint32_t i = 0; i < p.metrics.size(); ++i)
    {
        auto &m = p.metrics[i];
        m.current = measure(p.face(i, p.current));
        m.areaRatio = m.rest.nondegenerate ? std::optional<double>(m.current.area / m.rest.area) : std::nullopt;
    }
    p.coupling();
    p.refit();
    p.motionDirty = false;
}
void TriangleSurface::commit()
{
    impl->previous = impl->current;
    impl->motionDirty = true;
}
const std::vector<FaceMetric> &TriangleSurface::metrics() const
{
    return impl->metrics;
}
const SparseAdjacency &TriangleSurface::adjacency() const
{
    return impl->adjacency;
}
void TriangleSurface::setCouplingWeights(std::span<const double> w)
{
    require(w.size() == impl->adjacency.weights.size(), "coupling size mismatch");
    for (double x : w)
        require(std::isfinite(x) && x >= 0, "invalid coupling weight");
    impl->adjacency.weights.assign(w.begin(), w.end());
    impl->coupling();
}
const std::vector<MotionTriangle> &TriangleSurface::gpuTriangles() const
{
    if (impl->motionDirty)
    {
        impl->refit();
        impl->motionDirty = false;
    }
    return impl->triangles;
}
const std::vector<BvhNode> &TriangleSurface::gpuNodes() const
{
    if (impl->motionDirty)
    {
        impl->refit();
        impl->motionDirty = false;
    }
    return impl->nodes;
}
SphereContact TriangleSurface::sweepSphere(Vec3 start, Vec3 end, float radius, float a0, float a1,
                                           float maximumTime) const
{
    for (float x : {start.x, start.y, start.z, end.x, end.y, end.z, radius, a0, a1, maximumTime})
        require(std::isfinite(x), "nonfinite sphere sweep");
    require(radius >= 0 && a0 >= 0 && a1 >= a0 && a1 <= 1 && maximumTime >= 0 && maximumTime <= 1,
            "invalid sweep interval/radius");
    gpuNodes();
    SphereContact best;
    best.time = maximumTime;
    auto &p = *impl;
    uint32_t n = 0;
    while (n < p.nodes.size())
    {
        auto &node = p.nodes[n];
        if (!rayBounds(D(start), D(end), node, radius + std::max(2e-6f, radius * .001f), best.time))
        {
            n = node.meta[2];
            continue;
        }
        if (node.meta[1])
            for (uint32_t k = node.meta[0]; k < node.meta[0] + node.meta[1]; ++k)
            {
                auto hit = sweepTriangle(D(start), D(end), radius, p.triangles[k], a0, a1, best.time, p.order[k]);
                if (hit.hit && (!best.hit || hit.time < best.time))
                    best = hit;
            }
        ++n;
    }
    return best;
}
FacePairs TriangleSurface::nearPairs(const TriangleSurface &other, float padding, size_t limit, bool exclude) const
{
    require(std::isfinite(padding) && padding >= 0 && limit > 0, "invalid near-pair query");
    gpuNodes(); other.gpuNodes();
    auto &a=*impl; auto &b=*other.impl;
    FacePairs out;
    std::vector<std::pair<uint32_t,uint32_t>> stack{{0,0}};
    while (!stack.empty()) {
        auto [i,j]=stack.back(); stack.pop_back();
        const auto &n=a.nodes[i]; const auto &m=b.nodes[j];
        bool overlap=true;
        for(int k=0;k<3;++k) overlap &= n.minimum[k] <= m.maximum[k]+padding && m.minimum[k] <= n.maximum[k]+padding;
        if(!overlap) continue;
        if(n.meta[1] && m.meta[1]) {
            for(uint32_t x=n.meta[0];x<n.meta[0]+n.meta[1];++x)
            for(uint32_t y=m.meta[0];y<m.meta[0]+m.meta[1];++y) {
                uint32_t fa=a.order[x], fb=b.order[y];
                if(this==&other) {
                    if(fa>=fb) continue;
                    bool shared=false;
                    if(exclude) for(int p=0;p<3;++p) for(int q=0;q<3;++q)
                        shared |= a.indices[fa*3+p]==a.indices[fb*3+q];
                    if(shared) continue;
                }
                // Per-face swept bounds avoid filling the budget with unrelated leaf siblings.
                bool near=true;
                for(int k=0;k<3;++k) {
                    float amin=INFINITY,amax=-INFINITY,bmin=INFINITY,bmax=-INFINITY;
                    for(int v=0;v<3;++v) {
                        amin=std::min({amin,a.triangles[x].previous[v][k],a.triangles[x].current[v][k]});
                        amax=std::max({amax,a.triangles[x].previous[v][k],a.triangles[x].current[v][k]});
                        bmin=std::min({bmin,b.triangles[y].previous[v][k],b.triangles[y].current[v][k]});
                        bmax=std::max({bmax,b.triangles[y].previous[v][k],b.triangles[y].current[v][k]});
                    }
                    near &= amin<=bmax+padding && bmin<=amax+padding;
                }
                if(!near) continue;
                if(out.pairs.size()==limit) {out.truncated=true;return out;}
                out.pairs.push_back({fa,fb});
            }
        } else if(!n.meta[1]) {stack.emplace_back(i+1,j);stack.emplace_back(n.meta[3],j);}
        else {stack.emplace_back(i,j+1);stack.emplace_back(i,m.meta[3]);}
    }
    return out;
}
ContactSet TriangleSurface::contacts(const TriangleSurface &other, size_t limit, bool exclude) const
{
    require(limit > 0, "zero contact capacity");
    gpuNodes();
    other.gpuNodes();
    auto &a = *impl;
    auto &b = *other.impl;
    ContactSet out;
    std::vector<std::pair<uint32_t, uint32_t>> stack{{0, 0}};
    while (!stack.empty())
    {
        auto [i, j] = stack.back();
        stack.pop_back();
        auto &n = a.nodes[i];
        auto &m = b.nodes[j];
        if (!boundsOverlap(n, m))
            continue;
        if (n.meta[1] && m.meta[1])
        {
            for (uint32_t x = n.meta[0]; x < n.meta[0] + n.meta[1]; ++x)
                for (uint32_t y = m.meta[0]; y < m.meta[0] + m.meta[1]; ++y)
                {
                    uint32_t fa = a.order[x], fb = b.order[y];
                    if (this == &other)
                    {
                        if (fa >= fb)
                            continue;
                        if (exclude)
                        {
                            bool shared = false;
                            for (int p = 0; p < 3; ++p)
                                for (int q = 0; q < 3; ++q)
                                    shared |= a.indices[fa * 3 + p] == a.indices[fb * 3 + q];
                            if (shared)
                                continue;
                        }
                    }
                    auto contact = intersect(a.face(fa, a.current), b.face(fb, b.current));
                    if (contact)
                    {
                        if (out.contacts.size() == limit)
                        {
                            out.truncated = true;
                            return out;
                        }
                        out.contacts.push_back({fa, fb, *contact});
                    }
                }
        }
        else if (!n.meta[1])
        {
            stack.emplace_back(i + 1, j);
            stack.emplace_back(n.meta[3], j);
        }
        else
        {
            stack.emplace_back(i, j + 1);
            stack.emplace_back(i, m.meta[3]);
        }
    }
    return out;
}
} // namespace rme::physics::tmamts
