#pragma once

#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <tuple>
#include <vector>

struct Url {
    std::string scheme, host, path;
    int port = 0;
    std::string str() const;
};

Url parse_url(const std::string& text);
Url resolve_url(const Url& base, const std::string& href);

struct Response {
    int status = 0;
    std::map<std::string, std::string> headers;
    std::string body;
    Url url;
};

Response fetch(const Url& url);
std::string decode_chunked(const std::string& body);
std::string to_utf8(const std::string& body, const std::string& content_type);

struct Color {
    uint8_t r = 0, g = 0, b = 0, a = 0;
};

enum class Display { Inline, Block, ListItem, TableRow, None };

struct Style {
    Display display = Display::Inline;
    Color color{0, 0, 0, 255};
    Color background;
    Color border_color{0, 0, 0, 255};
    int font_size = 16;
    bool bold = false, italic = false, underline = false, mono = false, pre = false, no_marker = false;
    std::string text_align = "left";
    int margin[4] = {}, padding[4] = {}, border[4] = {};
    bool margin_auto = false;
    int width = -1, max_width = -1;
};

struct Node {
    enum Kind { Element, Text } kind = Element;
    std::string tag;
    std::map<std::string, std::string> attrs;
    std::vector<std::string> classes;
    std::string text;
    std::vector<std::unique_ptr<Node>> children;
    Node* parent = nullptr;
    Style style;

    std::string attr(const std::string& name) const;
};

std::string decode_entities(const std::string& text);
std::unique_ptr<Node> parse_html(const std::string& html);

struct Compound {
    std::string tag, id;
    std::vector<std::string> classes;
    bool child = false;
};

struct Rule {
    std::vector<Compound> chain;
    int specificity = 0;
    int order = 0;
    std::vector<std::pair<std::string, std::string>> decls;
};

extern const char* const default_css;
std::vector<Rule> parse_css(const std::string& css, int& order);
void apply_styles(Node& root, std::vector<Rule> rules);

struct FontKey {
    int size = 16;
    bool bold = false, italic = false, mono = false;
    bool operator<(const FontKey& o) const {
        return std::tie(size, bold, italic, mono) < std::tie(o.size, o.bold, o.italic, o.mono);
    }
};

int text_width(const std::string& text, const FontKey& font);
int line_height(const FontKey& font);
int font_ascent(const FontKey& font);

struct DrawCmd {
    enum Kind { Fill, Text } kind;
    int x, y, w, h;
    Color color;
    std::string text;
    FontKey font;
};

struct LinkArea {
    int x, y, w, h;
    std::string href;
};

struct Page {
    std::vector<DrawCmd> cmds;
    std::vector<LinkArea> links;
    int height = 0;
};

Page layout(Node& root, int width);
