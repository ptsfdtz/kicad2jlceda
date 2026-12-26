#include "sexpr.hpp"
#include <charconv>
#include <cmath>
#include <fstream>
#include <iterator>
#include <stdexcept>

namespace k2e {
std::string_view Node::at(std::size_t i) const {
    return i < items.size() && !items[i].list ? std::string_view(items[i].atom) : std::string_view{};
}
const Node& Node::get(std::string_view key) const {
    for (const auto& item : items)
        if (item.list && item.tag() == key) return item;
    static const Node empty;
    return empty;
}
std::vector<const Node*> Node::all(std::string_view key) const {
    std::vector<const Node*> found;
    for (const auto& item : items)
        if (item.list && item.tag() == key) found.push_back(&item);
    return found;
}
std::string_view Node::value(std::string_view key, std::string_view fallback) const {
    const auto& child = get(key);
    return child.items.size() >= 2 ? child.at(1) : fallback;
}
double Node::number(std::string_view key, double fallback) const {
    return decimal(value(key), fallback);
}
bool Node::has(std::string_view key) const {
    for (const auto& item : items)
        if (item.list ? item.tag() == key : item.atom == key) return true;
    return false;
}
double decimal(std::string_view s, double fallback) {
    if (s.empty()) return fallback;
    const auto input = s;
    if (s.front() == '+') {
        s.remove_prefix(1);
        if (s.empty() || s.front() == '-' || s.front() == '+')
            throw std::runtime_error("invalid number: " + std::string(input));
    }
    double value{};
    const auto [end, error] = std::from_chars(s.data(), s.data() + s.size(), value);
    if (error != std::errc{} || end != s.data() + s.size() || !std::isfinite(value))
        throw std::runtime_error("invalid number: " + std::string(input));
    return value;
}

namespace {
class Parser {
    std::string_view source;
    std::size_t i = 0;

    [[noreturn]] void fail(const char* message) const {
        throw std::runtime_error(std::string(message) + " at byte " + std::to_string(i));
    }
    void skip() {
        while (i < source.size()) {
            if (static_cast<unsigned char>(source[i]) <= ' ') ++i;
            else if (source[i] == '#' || source[i] == ';') {
                while (i < source.size() && source[i] != '\n' && source[i] != '\r') ++i;
            } else break;
        }
    }
    Node node(unsigned depth) {
        skip();
        if (i == source.size()) fail("unexpected end");
        if (depth > 128) fail("S-expression nesting limit exceeded");
        Node result;
        if (source[i] == '(') {
            ++i;
            result.list = true;
            skip();
            while (i < source.size() && source[i] != ')') {
                result.items.push_back(node(depth + 1));
                skip();
            }
            if (i == source.size()) fail("unclosed list");
            ++i;
        } else if (source[i] == '"') {
            ++i;
            while (i < source.size()) {
                char c = source[i++];
                if (c == '"') return result;
                if (c == '\\' && i < source.size()) {
                    c = source[i++];
                    switch (c) {
                    case 'n': c = '\n'; break;
                    case 'r': c = '\r'; break;
                    case 't': c = '\t'; break;
                    case '\\': case '"': break;
                    default: result.atom += '\\'; break;
                    }
                }
                result.atom += c;
            }
            fail("unclosed string");
        } else {
            auto first = i;
            while (i < source.size() && static_cast<unsigned char>(source[i]) > ' ' &&
                   source[i] != '(' && source[i] != ')') ++i;
            if (i == first) fail("unexpected ')'");
            result.atom = source.substr(first, i - first);
        }
        return result;
    }
public:
    explicit Parser(std::string_view text) : source(text) {
        if (source.starts_with("\xef\xbb\xbf")) i = 3;
    }
    Node parse() {
        auto result = node(0);
        skip();
        if (i != source.size()) fail("trailing input");
        return result;
    }
};
}
Node parse(std::string_view source) { return Parser(source).parse(); }
std::string read_file(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) throw std::runtime_error("cannot read " + utf8(path));
    return {std::istreambuf_iterator<char>(in), {}};
}
std::string utf8(const std::filesystem::path& path) {
    const auto text = path.u8string();
    return {text.begin(), text.end()};
}
} // namespace k2e
