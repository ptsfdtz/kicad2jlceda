#pragma once
#include "sexpr.hpp"
#include <json.hpp>
#include <vector>

namespace k2e {
using Json = nlohmann::json;
struct Point {
    double x = 0, y = 0;
    bool operator==(const Point&) const = default;
};
using Path = std::vector<Point>;
using Paths = std::vector<Path>;
Point operator+(Point a, Point b);
Point operator-(Point a, Point b);
Point operator*(Point p, double scale);
double length(Point p);
Point rotate(Point p, double degrees);
Point point(const Node& n);
Point eda(Point mm);
constexpr double mil(double mm) { return mm * 5000.0 / 127.0; }
Path points(const Node& n);
Path arc(Point start, Point mid, Point end);
Path graphic(const Node& item);
Path rounded_rectangle(Point size, double radius);
Paths outline_geometry(const Paths& shapes, double offset = 0, bool keep_winding = false);
double signed_area(const Path& path);
Paths stroke_geometry(const Path& line, double width);
Paths hole_free_geometry(const Paths& outlines);
Json path_json(Path path, bool closed);
} // namespace k2e
