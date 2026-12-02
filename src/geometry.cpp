#include "geometry.hpp"
#include <clipper2/clipper.h>
#include <algorithm>
#include <cmath>
#include <numbers>
#include <stdexcept>

namespace k2e {
Point operator+(Point a, Point b) { return {a.x+b.x, a.y+b.y}; }
Point operator-(Point a, Point b) { return {a.x-b.x, a.y-b.y}; }
Point operator*(Point p, double s) { return {p.x*s, p.y*s}; }
double length(Point p) { return std::hypot(p.x,p.y); }
Point rotate(Point p, double deg) {
    double a = deg * std::numbers::pi / 180;
    const double c = std::cos(a), s = std::sin(a);
    return {c*p.x - s*p.y, s*p.x + c*p.y};
}
Point point(const Node& n) { return {decimal(n.at(1)), decimal(n.at(2))}; }
Point eda(Point p) { return {mil(p.x), -mil(p.y)}; }
Path points(const Node& n) {
    Path result;
    for (const auto* xy : n.all("xy")) result.push_back(point(*xy));
    return result;
}
namespace {
constexpr double full = 2 * std::numbers::pi;
double normalize(double a) { return std::fmod(a + full, full); }
Path sweep(Point center, double r, double start, double angle) {
    if (r <= 0) return {center};
    const double step = std::min(0.12, 2 * std::acos(std::max(-1.0, 1 - 0.00020/r)));
    const auto count = std::max(1, static_cast<int>(std::ceil(std::abs(angle)/step)));
    Path out;
    for (int i = 0; i <= count; ++i) {
        const double a = start + angle*i/count;
        out.push_back(center + Point{r*std::cos(a), r*std::sin(a)});
    }
    return out;
}
}
Path arc(Point a, Point m, Point b) {
    const Point v = m-a, w = b-a;
    const double det = 2*(v.x*w.y-v.y*w.x);
    if (std::abs(det) < 1e-14) return {a,m,b};
    const Point c = a + Point{((v.x*v.x+v.y*v.y)*w.y-(w.x*w.x+w.y*w.y)*v.y)/det,
                             (v.x*(w.x*w.x+w.y*w.y)-w.x*(v.x*v.x+v.y*v.y))/det};
    const double start = std::atan2(a.y-c.y,a.x-c.x);
    const double middle = normalize(std::atan2(m.y-c.y,m.x-c.x)-start);
    double angle = normalize(std::atan2(b.y-c.y,b.x-c.x)-start);
    if (middle > angle) angle -= full;
    auto out = sweep(c,length(a-c),start,angle);
    out.front() = a;
    out.back() = b;
    return out;
}
Path graphic(const Node& item) {
    const auto tag = item.tag();
    const Point a = point(item.get("start")), b = point(item.get("end"));
    if (tag.ends_with("_line") || tag == "segment") return {a,b};
    if (tag.ends_with("_arc") || tag == "arc") {
        if (item.has("mid")) return arc(a,point(item.get("mid")),b);
        const double angle = -item.number("angle");
        const Point offset = b-a;
        auto out = sweep(a,length(offset),std::atan2(offset.y,offset.x),
                         angle*std::numbers::pi/180);
        out.front() = b;
        return out;
    }
    if (tag.ends_with("_rect")) return {a,{b.x,a.y},b,{a.x,b.y},a};
    if (tag.ends_with("_circle")) {
        const Point c = point(item.get("center"));
        auto out = sweep(c,length(b-c),0,full);
        out.back() = out.front();
        return out;
    }
    if (tag.ends_with("_curve") || tag.ends_with("_bezier")) {
        const auto p = points(item.get("pts"));
        if (p.size() != 4) return {};
        const int count = std::clamp(static_cast<int>(std::ceil(
            (length(p[1]-p[0])+length(p[2]-p[1])+length(p[3]-p[2]))/0.025)),8,2048);
        Path out;
        for (int i=0; i<=count; ++i) {
            const double t = double(i)/count, u = 1-t;
            out.push_back(p[0]*(u*u*u)+p[1]*(3*u*u*t)+p[2]*(3*u*t*t)+p[3]*(t*t*t));
        }
        return out;
    }
    return points(item.get("pts"));
}
Path rounded_rectangle(Point size, double r) {
    if (size.x <= 0 || size.y <= 0) return {};
    const double x = size.x/2, y = size.y/2;
    r = std::clamp(r,0.0,std::min(x,y));
    if (r < 1e-9) return {{x,y},{-x,y},{-x,-y},{x,-y}};
    Path out;
    for (int i=0; i<4; ++i) {
        const Point c{(i==0 || i==3 ? 1 : -1)*(x-r),(i<2 ? 1 : -1)*(y-r)};
        auto corner = sweep(c,r,i*full/4,full/4);
        out.insert(out.end(),corner.begin(),corner.end());
    }
    return out;
}
namespace {
using namespace Clipper2Lib;
constexpr double scale = 1e6;
Path64 integer_path(const Path& path) {
    Path64 out;
    for (auto p : path) out.emplace_back(std::llround(p.x*scale),std::llround(p.y*scale));
    return out;
}
Paths point_paths(const Paths64& paths) {
    Paths out;
    for (const auto& contour : paths) {
        Path p;
        for (const auto v : contour) p.push_back({double(v.x)/scale,double(v.y)/scale});
        out.push_back(std::move(p));
    }
    return out;
}
}
double signed_area(const Path& p) {
    double area = 0;
    for (std::size_t i=0; i<p.size(); ++i) {
        const auto a=p[i], b=p[(i+1)%p.size()];
        area += a.x*b.y-a.y*b.x;
    }
    return area/2;
}
Paths outline_geometry(const Paths& shapes, double offset, bool keep_winding) {
    Paths64 in;
    for (const auto& s : shapes) {
        if (s.size()<3) continue;
        auto p = integer_path(s);
        if (!keep_winding && !IsPositive(p)) std::reverse(p.begin(),p.end());
        in.push_back(std::move(p));
    }
    auto united = Union(in, FillRule::NonZero);
    if (offset != 0)
        united = InflatePaths(united,offset*scale,JoinType::Round,EndType::Polygon,2,100);
    return point_paths(united);
}
Paths stroke_geometry(const Path& line, double width) {
    if (line.empty() || width <= 0) return {};
    if (line.size() == 1 || (line.size() == 2 && line[0] == line[1])) {
        auto circle = rounded_rectangle({width,width},width/2);
        for (auto& p : circle) p = p + line.front();
        return {circle};
    }
    const auto end = line.front() == line.back() ? EndType::Joined : EndType::Round;
    return point_paths(InflatePaths(Paths64{integer_path(line)},width*scale/2,
                                   JoinType::Round,end,2,100));
}
Paths hole_free_geometry(const Paths& outlines) {
    Paths exteriors, holes;
    const auto rightmost = [](const Path& p) {
        return std::max_element(p.begin(),p.end(),[](Point a, Point b){return a.x<b.x;});
    };
    for (const auto& p : outlines) {
        if (p.size()<3) continue;
        if (signed_area(p)>0) exteriors.push_back(p);
        else holes.push_back(p);
    }
    std::sort(holes.begin(),holes.end(),[&](const Path& a,const Path& b){
        return rightmost(a)->x>rightmost(b)->x;
    });
    for (auto& hole : holes) {
        std::rotate(hole.begin(),hole.begin()+(rightmost(hole)-hole.cbegin()),hole.end());
        const auto h=hole.front();
        Point bridge{1e12,h.y};
        Path* outline=nullptr;
        std::size_t edge=0;
        for (auto& exterior : exteriors) {
            for (std::size_t i=0;i<exterior.size();++i) {
                const auto a=exterior[i], b=exterior[(i+1)%exterior.size()];
                if ((a.y>h.y)==(b.y>h.y)) continue;
                const double x=a.x+(b.x-a.x)*(h.y-a.y)/(b.y-a.y);
                if (x<h.x || x>=bridge.x) continue;
                bridge.x=x;
                outline=&exterior;
                edge=i;
            }
        }
        if (!outline) {
            Paths64 in, triangles;
            for (const auto& p : outlines) in.push_back(integer_path(p));
            if (Triangulate(in,triangles) != TriangulateResult::success)
                throw std::runtime_error("cannot triangulate polygon with holes");
            return point_paths(triangles);
        }
        // Connect each interior contour to the shell with a zero-width cut.
        Path cut{bridge};
        cut.insert(cut.end(),hole.begin(),hole.end());
        cut.push_back(h);
        cut.push_back(bridge);
        outline->insert(outline->begin()+edge+1,cut.begin(),cut.end());
    }
    return exteriors;
}
Json path_json(Path p, bool closed) {
    if (p.size()<2) throw std::runtime_error("degenerate path");
    if (closed && p.front()!=p.back()) p.push_back(p.front());
    Json path = Json::array({p.front().x,p.front().y,"L"});
    for (std::size_t i=1; i<p.size(); ++i) {
        path.push_back(p[i].x);
        path.push_back(p[i].y);
    }
    return path;
}
} // namespace k2e
