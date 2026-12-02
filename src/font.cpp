#include "font.hpp"
#include <algorithm>
#include <cmath>
#include <iterator>

namespace k2e {
namespace {
#include "newstroke.inc"

std::u32string codepoints(std::string_view data) {
    std::u32string out;
    for (std::size_t i=0; i<data.size();) {
        const auto c = static_cast<unsigned char>(data[i++]);
        const int extra = c < 0x80 ? 0 : c < 0xe0 ? 1 : c < 0xf0 ? 2 : 3;
        unsigned value = extra == 0 ? c : c & (0x7f >> (extra+1));
        if (i+extra > data.size()) break;
        for (int j=0; j<extra; ++j)
            value = (value<<6) | (static_cast<unsigned char>(data[i++]) & 0x3f);
        out.push_back(static_cast<char32_t>(value));
    }
    return out;
}
std::string_view glyph(char32_t c) {
    if (c < U' ' || c-U' ' >= std::size(newstroke_font)) c = U'?';
    return newstroke_font[c-U' '];
}
double nm_round(double mm) { return std::round(mm*1e6)/1e6; }

struct Line {
    Paths strokes;
    double advance = 0;
};
void render(Line& line, std::u32string_view chars, Point size, bool italic,
            double y = 0, unsigned depth = 0) {
    constexpr double italic_tilt = 1.0/8;
    for (std::size_t i=0; i<chars.size(); ++i) {
        const auto c = chars[i];
        if ((c==U'~' || c==U'^' || c==U'_') && depth < 16 &&
            i+1 < chars.size() && chars[i+1]==U'{') {
            std::size_t end = i+2;
            int nesting = 1;
            for (; end<chars.size() && nesting; ++end) {
                if (chars[end]==U'{') ++nesting;
                if (chars[end]==U'}') --nesting;
            }
            if (nesting == 0) {
                const auto start = line.advance;
                const bool over = c==U'~';
                render(line,chars.substr(i+2,end-i-3),over ? size : size*0.8,italic,
                       y + (over ? 0 : c==U'^' ? -0.35*size.y : 0.2*size.y),depth+1);
                if (over) line.strokes.push_back({{start,y-size.y*1.17},
                                                  {line.advance,y-size.y*1.17}});
                i = end-1;
                continue;
            }
        }
        if (c==U'\t') {
            const double tab = 4*size.x;
            if (tab>0) line.advance = (std::floor(line.advance/tab)+1)*tab;
            continue;
        }
        const auto g = glyph(c);
        if (g.size()<2) continue;
        Path path;
        for (std::size_t j=2; j+1<g.size(); j+=2) {
            if (g[j]==' ' && g[j+1]=='R') {
                if (!path.empty()) line.strokes.push_back(std::move(path));
                path.clear();
                continue;
            }
            const double h = double(g[j+1]-'R'-8)/21;
            const double x = double(g[j]-g[0])/21 - (italic ? h*italic_tilt : 0);
            path.push_back({line.advance+nm_round(x*size.x),y+nm_round(h*size.y)});
        }
        if (!path.empty()) line.strokes.push_back(std::move(path));
        line.advance += nm_round(double(g[1]-g[0])*size.x/21);
    }
}
}
Paths text_strokes(const Text& t) {
    const auto all = codepoints(t.value);
    const double pitch = t.size.y * 1.5 * 0.9583 * t.line_spacing;
    const auto lines = static_cast<double>(std::count(all.begin(),all.end(),U'\n'));
    const double total = t.size.y*1.17 + lines*pitch;
    double y = t.size.y-t.width*0.052 - (t.vertical+1)*total/2;
    Paths out;
    std::size_t first=0;
    while (first<=all.size()) {
        auto end = all.find(U'\n',first);
        if (end==std::u32string::npos) end = all.size();
        Line line;
        render(line,std::u32string_view(all).substr(first,end-first),t.size,t.italic);
        const double x = t.horizontal==0 ? -line.advance/2 :
                         t.horizontal<0 ? t.width/1.52 : -line.advance-t.width/1.52;
        for (auto& path : line.strokes) {
            for (auto& p : path) {
                const Point q{(p.x+x)*(t.mirror ? -1 : 1),p.y+y};
                p = t.position + rotate(q,-t.angle);
            }
            out.push_back(std::move(path));
        }
        first = end+1;
        y += pitch;
    }
    return out;
}
} // namespace k2e
