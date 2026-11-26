#include "browser.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <sstream>

const char* const default_css = R"(
html, body, div, p, h1, h2, h3, h4, h5, h6, ul, ol, dl, dt, dd, pre, blockquote, hr,
header, footer, nav, section, article, aside, main, form, table, thead, tbody, tfoot,
address, figure, figcaption, fieldset, center, details, summary, caption, menu { display: block; }
li { display: list-item; }
tr { display: table-row; }
td, th { display: block; padding: 1px 4px; }
head, script, style, title, meta, link, template, svg, iframe, canvas, video, audio, select { display: none; }
body { margin: 8px; }
p, ul, ol, dl, pre, blockquote, figure { margin-top: 1em; margin-bottom: 1em; }
h1 { font-size: 2em; margin-top: 0.67em; margin-bottom: 0.67em; font-weight: bold; }
h2 { font-size: 1.5em; margin-top: 0.83em; margin-bottom: 0.83em; font-weight: bold; }
h3 { font-size: 1.17em; margin-top: 1em; margin-bottom: 1em; font-weight: bold; }
h4 { margin-top: 1.33em; margin-bottom: 1.33em; font-weight: bold; }
h5 { font-size: 0.83em; margin-top: 1.67em; margin-bottom: 1.67em; font-weight: bold; }
h6 { font-size: 0.67em; margin-top: 2.33em; margin-bottom: 2.33em; font-weight: bold; }
ul, ol, menu { padding-left: 40px; }
blockquote, figure { margin-left: 40px; margin-right: 40px; }
dd { margin-left: 40px; }
b, strong, dt, th { font-weight: bold; }
i, em, cite, var, address, dfn { font-style: italic; }
u, ins { text-decoration: underline; }
a { color: #0000ee; text-decoration: underline; }
pre, code, kbd, samp, tt { font-family: monospace; }
pre { white-space: pre; }
hr { border: 1px solid #888888; margin-top: 0.5em; margin-bottom: 0.5em; }
center { text-align: center; }
table { text-align: left; }
small { font-size: 0.83em; }
)";

namespace {

std::string lower(std::string s) {
    for (auto& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string trim(const std::string& s) {
    size_t b = s.find_first_not_of(" \t\r\n");
    if (b == std::string::npos) return "";
    size_t e = s.find_last_not_of(" \t\r\n");
    return s.substr(b, e - b + 1);
}

std::vector<std::string> words(const std::string& s) {
    std::istringstream in(s);
    std::vector<std::string> out;
    for (std::string w; in >> w;) out.push_back(w);
    return out;
}

bool parse_color(std::string v, Color& out) {
    static const std::map<std::string, Color> named = {
        {"black", {0, 0, 0, 255}}, {"white", {255, 255, 255, 255}}, {"red", {255, 0, 0, 255}},
        {"green", {0, 128, 0, 255}}, {"blue", {0, 0, 255, 255}}, {"gray", {128, 128, 128, 255}},
        {"grey", {128, 128, 128, 255}}, {"silver", {192, 192, 192, 255}}, {"maroon", {128, 0, 0, 255}},
        {"purple", {128, 0, 128, 255}}, {"navy", {0, 0, 128, 255}}, {"teal", {0, 128, 128, 255}},
        {"olive", {128, 128, 0, 255}}, {"lime", {0, 255, 0, 255}}, {"aqua", {0, 255, 255, 255}},
        {"fuchsia", {255, 0, 255, 255}}, {"yellow", {255, 255, 0, 255}}, {"orange", {255, 165, 0, 255}},
        {"darkgray", {169, 169, 169, 255}}, {"lightgray", {211, 211, 211, 255}}, {"darkblue", {0, 0, 139, 255}},
        {"darkred", {139, 0, 0, 255}}, {"darkgreen", {0, 100, 0, 255}}, {"transparent", {0, 0, 0, 0}},
    };
    v = lower(trim(v));
    if (auto it = named.find(v); it != named.end()) {
        out = it->second;
        return true;
    }
    if (v.size() > 1 && v[0] == '#') {
        std::string hex = v.substr(1);
        if (hex.size() == 3 || hex.size() == 4) {
            std::string full;
            for (size_t i = 0; i < 3; i++) full += std::string(2, hex[i]);
            hex = full;
        }
        if (hex.size() != 6 && hex.size() != 8) return false;
        if (hex.find_first_not_of("0123456789abcdef") != std::string::npos) return false;
        unsigned long rgb = std::strtoul(hex.substr(0, 6).c_str(), nullptr, 16);
        out = {static_cast<uint8_t>(rgb >> 16), static_cast<uint8_t>(rgb >> 8), static_cast<uint8_t>(rgb), 255};
        return true;
    }
    if (v.compare(0, 4, "rgb(") == 0 || v.compare(0, 5, "rgba(") == 0) {
        std::string inner = v.substr(v.find('(') + 1);
        inner = inner.substr(0, inner.find(')'));
        std::replace(inner.begin(), inner.end(), ',', ' ');
        std::replace(inner.begin(), inner.end(), '/', ' ');
        auto parts = words(inner);
        if (parts.size() < 3) return false;
        uint8_t channel[3];
        for (int i = 0; i < 3; i++) {
            double x = std::strtod(parts[i].c_str(), nullptr);
            if (parts[i].back() == '%') x = x * 255 / 100;
            channel[i] = static_cast<uint8_t>(std::clamp(x, 0.0, 255.0));
        }
        double alpha = parts.size() > 3 ? std::strtod(parts[3].c_str(), nullptr) : 1.0;
        if (parts.size() > 3 && parts[3].back() == '%') alpha /= 100;
        out = {channel[0], channel[1], channel[2], static_cast<uint8_t>(std::clamp(alpha, 0.0, 1.0) * 255)};
        return true;
    }
    return false;
}

bool parse_length(const std::string& v, int font_size, int& out) {
    std::string s = lower(trim(v));
    if (s == "0") {
        out = 0;
        return true;
    }
    char* end = nullptr;
    double x = std::strtod(s.c_str(), &end);
    if (end == s.c_str()) return false;
    std::string unit = end;
    if (unit == "px") out = static_cast<int>(x);
    else if (unit == "em") out = static_cast<int>(x * font_size);
    else if (unit == "rem") out = static_cast<int>(x * 16);
    else if (unit == "pt") out = static_cast<int>(x * 4 / 3);
    else return false;
    return true;
}

void four_sides(const std::string& prefix, const std::string& suffix, const std::string& value,
                std::vector<std::pair<std::string, std::string>>& out) {
    static const char* sides[] = {"top", "right", "bottom", "left"};
    auto v = words(value);
    if (v.empty() || v.size() > 4) return;
    std::string expanded[4];
    if (v.size() == 1) expanded[0] = expanded[1] = expanded[2] = expanded[3] = v[0];
    if (v.size() == 2) { expanded[0] = expanded[2] = v[0]; expanded[1] = expanded[3] = v[1]; }
    if (v.size() == 3) { expanded[0] = v[0]; expanded[1] = expanded[3] = v[1]; expanded[2] = v[2]; }
    if (v.size() == 4) for (int i = 0; i < 4; i++) expanded[i] = v[i];
    for (int i = 0; i < 4; i++) out.push_back({prefix + "-" + sides[i] + suffix, expanded[i]});
}

void expand_border(const std::vector<std::string>& sides, const std::string& value,
                   std::vector<std::pair<std::string, std::string>>& out) {
    std::string width = "medium";
    for (const auto& token : words(value)) {
        Color c;
        std::string t = lower(token);
        if (t == "none" || t == "hidden") width = "0";
        else if (parse_color(t, c)) out.push_back({"border-color", t});
        else if (t == "thin" || t == "medium" || t == "thick" || std::isdigit(static_cast<unsigned char>(t[0])))
            width = t;
    }
    for (const auto& side : sides) out.push_back({"border-" + side + "-width", width});
}

std::vector<std::pair<std::string, std::string>> parse_declarations(const std::string& block) {
    std::vector<std::pair<std::string, std::string>> out;
    std::stringstream ss(block);
    for (std::string decl; std::getline(ss, decl, ';');) {
        size_t colon = decl.find(':');
        if (colon == std::string::npos) continue;
        std::string prop = lower(trim(decl.substr(0, colon)));
        std::string value = trim(decl.substr(colon + 1));
        size_t important = lower(value).find("!important");
        if (important != std::string::npos) value = trim(value.substr(0, important));
        if (prop.empty() || value.empty()) continue;

        if (prop == "margin" || prop == "padding") four_sides(prop, "", value, out);
        else if (prop == "border-width") four_sides("border", "-width", value, out);
        else if (prop == "border") expand_border({"top", "right", "bottom", "left"}, value, out);
        else if (prop == "border-top" || prop == "border-right" || prop == "border-bottom" || prop == "border-left")
            expand_border({prop.substr(7)}, value, out);
        else if (prop == "background") {
            for (const auto& token : words(value)) {
                Color c;
                if (parse_color(token, c)) out.push_back({"background-color", token});
            }
        } else {
            out.push_back({prop, value});
        }
    }
    return out;
}

bool parse_compound(const std::string& text, Compound& c) {
    size_t i = 0;
    auto name = [&]() {
        size_t start = i;
        while (i < text.size() && (std::isalnum(static_cast<unsigned char>(text[i])) || text[i] == '-' || text[i] == '_'))
            i++;
        return text.substr(start, i - start);
    };
    if (i < text.size() && text[i] == '*') {
        c.tag = "*";
        i++;
    } else {
        c.tag = lower(name());
    }
    while (i < text.size()) {
        char kind = text[i++];
        std::string n = name();
        if (n.empty()) return false;
        if (kind == '.') c.classes.push_back(n);
        else if (kind == '#') c.id = n;
        else return false;
    }
    return !c.tag.empty() || !c.id.empty() || !c.classes.empty();
}

bool parse_selector(std::string text, Rule& rule) {
    if (text.find_first_of("+~[:") != std::string::npos) return false;
    std::string spaced;
    for (char c : text) spaced += c == '>' ? std::string(" > ") : std::string(1, c);
    bool child = false;
    for (const auto& part : words(spaced)) {
        if (part == ">") {
            if (rule.chain.empty() || child) return false;
            child = true;
            continue;
        }
        Compound c;
        if (!parse_compound(part, c)) return false;
        c.child = child;
        child = false;
        rule.specificity += (c.id.empty() ? 0 : 100) + 10 * static_cast<int>(c.classes.size()) +
                            (c.tag.empty() || c.tag == "*" ? 0 : 1);
        rule.chain.push_back(c);
    }
    return !rule.chain.empty() && !child;
}

bool compound_matches(const Compound& c, const Node& n) {
    if (n.kind != Node::Element) return false;
    if (!c.tag.empty() && c.tag != "*" && c.tag != n.tag) return false;
    if (!c.id.empty() && c.id != n.attr("id")) return false;
    for (const auto& cls : c.classes)
        if (std::find(n.classes.begin(), n.classes.end(), cls) == n.classes.end()) return false;
    return true;
}

bool matches_from(const Rule& rule, size_t i, const Node* n) {
    if (!compound_matches(rule.chain[i], *n)) return false;
    if (i == 0) return true;
    if (rule.chain[i].child) return n->parent && matches_from(rule, i - 1, n->parent);
    for (const Node* p = n->parent; p; p = p->parent)
        if (matches_from(rule, i - 1, p)) return true;
    return false;
}

bool matches(const Rule& rule, const Node& n) { return matches_from(rule, rule.chain.size() - 1, &n); }

const int viewport_width = 1024;

bool media_matches(const std::string& query_list) {
    std::stringstream queries(lower(query_list));
    for (std::string query; std::getline(queries, query, ',');) {
        bool ok = true;
        std::string outside;
        size_t i = 0;
        while (i < query.size() && ok) {
            if (query[i] != '(') {
                outside += query[i++];
                continue;
            }
            size_t close = query.find(')', i);
            if (close == std::string::npos) close = query.size();
            std::string feature = query.substr(i + 1, close - i - 1);
            i = close + 1;
            size_t colon = feature.find(':');
            std::string name = trim(feature.substr(0, colon));
            std::string value = colon == std::string::npos ? "" : trim(feature.substr(colon + 1));
            int px = 0;
            if (name == "min-width" && parse_length(value, 16, px)) ok = viewport_width >= px;
            else if (name == "max-width" && parse_length(value, 16, px)) ok = viewport_width <= px;
            else if (name == "prefers-color-scheme") ok = value == "light";
            else ok = false;
        }
        for (const auto& word : words(outside))
            if (word != "screen" && word != "all" && word != "and" && word != "only") ok = false;
        if (ok) return true;
    }
    return false;
}

int font_size_value(const std::string& v, int parent) {
    static const std::map<std::string, int> keywords = {
        {"xx-small", 9}, {"x-small", 10}, {"small", 13}, {"medium", 16},
        {"large", 18}, {"x-large", 24}, {"xx-large", 32},
    };
    std::string s = lower(trim(v));
    if (auto it = keywords.find(s); it != keywords.end()) return it->second;
    if (s == "smaller") return parent * 5 / 6;
    if (s == "larger") return parent * 6 / 5;
    if (!s.empty() && s.back() == '%') return static_cast<int>(std::strtod(s.c_str(), nullptr) * parent / 100);
    int px = parent;
    parse_length(s, parent, px);
    return px;
}

Display display_value(const std::string& v) {
    std::string s = lower(trim(v));
    if (s == "none") return Display::None;
    if (s == "inline" || s == "inline-block" || s == "inline-flex" || s == "contents") return Display::Inline;
    if (s == "list-item") return Display::ListItem;
    if (s == "table-row") return Display::TableRow;
    return Display::Block;
}

void apply_declaration(Style& s, const std::string& prop, const std::string& value) {
    static const std::map<std::string, int> side_index = {{"top", 0}, {"right", 1}, {"bottom", 2}, {"left", 3}};
    std::string v = lower(value);
    Color c;
    int px = 0;

    if (prop == "display") s.display = display_value(v);
    else if (prop == "color" && parse_color(v, c)) s.color = c;
    else if (prop == "background-color" && parse_color(v, c)) s.background = c;
    else if (prop == "border-color" && parse_color(words(v).empty() ? v : words(v)[0], c)) s.border_color = c;
    else if (prop == "font-weight") s.bold = v == "bold" || v == "bolder" || std::atoi(v.c_str()) >= 600;
    else if (prop == "font-style") s.italic = v == "italic" || v == "oblique";
    else if (prop == "text-decoration" || prop == "text-decoration-line") s.underline = v.find("underline") != std::string::npos;
    else if (prop == "font-family")
        s.mono = v.find("mono") != std::string::npos || v.find("courier") != std::string::npos ||
                 v.find("consolas") != std::string::npos;
    else if (prop == "list-style" || prop == "list-style-type") s.no_marker = v.find("none") != std::string::npos;
    else if (prop == "white-space") s.pre = v == "pre" || v == "pre-wrap";
    else if (prop == "text-align") s.text_align = v == "center" ? "center" : v == "right" || v == "end" ? "right" : "left";
    else if (prop == "width" && parse_length(v, s.font_size, px)) s.width = px;
    else if (prop == "max-width" && parse_length(v, s.font_size, px)) s.max_width = px;
    else if (prop.compare(0, 7, "margin-") == 0 && side_index.count(prop.substr(7))) {
        int side = side_index.at(prop.substr(7));
        if (v == "auto") {
            if (side == 1 || side == 3) s.margin_auto = true;
        } else if (parse_length(v, s.font_size, px)) {
            s.margin[side] = px;
        }
    } else if (prop.compare(0, 8, "padding-") == 0 && side_index.count(prop.substr(8))) {
        if (parse_length(v, s.font_size, px)) s.padding[side_index.at(prop.substr(8))] = std::max(px, 0);
    } else if (prop.compare(0, 7, "border-") == 0 && prop.size() > 13 && prop.compare(prop.size() - 6, 6, "-width") == 0) {
        std::string side = prop.substr(7, prop.size() - 13);
        if (!side_index.count(side)) return;
        int width = v == "thin" ? 1 : v == "medium" ? 3 : v == "thick" ? 5 : 0;
        if (parse_length(v, s.font_size, px)) width = px;
        s.border[side_index.at(side)] = std::max(width, 0);
    }
}

void compute(Node& n, const Style& parent, const std::vector<Rule>& rules) {
    if (n.kind == Node::Text) return;

    Style s;
    s.color = parent.color;
    s.font_size = parent.font_size;
    s.bold = parent.bold;
    s.italic = parent.italic;
    s.underline = parent.underline;
    s.mono = parent.mono;
    s.pre = parent.pre;
    s.no_marker = parent.no_marker;
    s.text_align = parent.text_align;

    std::vector<std::pair<std::string, std::string>> decls;
    if (!n.attr("align").empty() && n.tag != "table" && n.tag != "img") decls.push_back({"text-align", n.attr("align")});
    if (!n.attr("bgcolor").empty()) decls.push_back({"background-color", n.attr("bgcolor")});
    if (n.tag == "font" && !n.attr("color").empty()) decls.push_back({"color", n.attr("color")});
    std::string width_attr = n.attr("width");
    if (!width_attr.empty() && width_attr.find_first_not_of("0123456789") == std::string::npos)
        decls.push_back({"width", width_attr + "px"});
    for (const auto& rule : rules)
        if (matches(rule, n)) decls.insert(decls.end(), rule.decls.begin(), rule.decls.end());
    auto inline_style = parse_declarations(n.attr("style"));
    decls.insert(decls.end(), inline_style.begin(), inline_style.end());

    for (const auto& [prop, value] : decls)
        if (prop == "font-size") s.font_size = std::clamp(font_size_value(value, parent.font_size), 6, 96);
    for (const auto& [prop, value] : decls) apply_declaration(s, prop, value);

    n.style = s;
    for (auto& child : n.children) compute(*child, s, rules);
}

}

std::vector<Rule> parse_css(const std::string& input, int& order) {
    std::string css;
    for (size_t i = 0; i < input.size(); i++) {
        if (input.compare(i, 2, "/*") == 0) {
            size_t end = input.find("*/", i + 2);
            if (end == std::string::npos) break;
            i = end + 1;
        } else {
            css += input[i];
        }
    }

    std::vector<Rule> rules;
    size_t pos = 0;
    while (pos < css.size()) {
        size_t open = css.find('{', pos);
        size_t semi = css.find(';', pos);
        std::string head = trim(css.substr(pos, open == std::string::npos ? std::string::npos : open - pos));

        if (!head.empty() && head[0] == '@' && semi < open) {
            pos = semi + 1;
            continue;
        }
        if (open == std::string::npos) break;

        if (!head.empty() && head[0] == '@') {
            int depth = 0;
            size_t i = open;
            for (; i < css.size(); i++) {
                if (css[i] == '{') depth++;
                else if (css[i] == '}' && --depth == 0) break;
            }
            if (lower(head).compare(0, 6, "@media") == 0 && media_matches(head.substr(6))) {
                auto inner = parse_css(css.substr(open + 1, i - open - 1), order);
                rules.insert(rules.end(), inner.begin(), inner.end());
            }
            pos = i + 1;
            continue;
        }

        size_t close = css.find('}', open);
        if (close == std::string::npos) close = css.size();
        auto decls = parse_declarations(css.substr(open + 1, close - open - 1));
        pos = close + 1;

        std::stringstream selectors(head);
        for (std::string selector; std::getline(selectors, selector, ',');) {
            Rule rule;
            if (!parse_selector(selector, rule)) continue;
            rule.order = order++;
            rule.decls = decls;
            rules.push_back(std::move(rule));
        }
    }
    return rules;
}

void apply_styles(Node& root, std::vector<Rule> rules) {
    std::stable_sort(rules.begin(), rules.end(), [](const Rule& a, const Rule& b) {
        return a.specificity != b.specificity ? a.specificity < b.specificity : a.order < b.order;
    });
    Style base;
    compute(root, base, rules);
    root.style.display = Display::Block;
}
