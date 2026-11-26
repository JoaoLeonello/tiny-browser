#include "browser.h"

#include <cctype>
#include <cstdlib>
#include <set>
#include <sstream>

namespace {

const std::set<std::string> void_tags = {
    "area", "base", "br", "col", "embed", "hr", "img", "input", "link", "meta", "param", "source", "track", "wbr",
};

const std::set<std::string> closes_paragraph = {
    "address", "article", "aside", "blockquote", "div", "dl", "fieldset", "footer", "form",
    "h1", "h2", "h3", "h4", "h5", "h6", "header", "hr", "main", "nav", "ol", "p", "pre",
    "section", "table", "ul",
};

std::string lower(std::string s) {
    for (auto& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

bool is_name_char(char c) {
    return std::isalnum(static_cast<unsigned char>(c)) || c == '-' || c == '_' || c == ':';
}

std::string encode_utf8(unsigned long cp) {
    std::string out;
    if (cp < 0x80) {
        out += static_cast<char>(cp);
    } else if (cp < 0x800) {
        out += static_cast<char>(0xC0 | (cp >> 6));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    } else if (cp < 0x10000) {
        out += static_cast<char>(0xE0 | (cp >> 12));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    } else {
        out += static_cast<char>(0xF0 | (cp >> 18));
        out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    }
    return out;
}

struct TreeBuilder {
    std::unique_ptr<Node> root;
    std::vector<Node*> stack;

    TreeBuilder() : root(std::make_unique<Node>()) {
        root->tag = "#document";
        stack.push_back(root.get());
    }

    Node* append(std::unique_ptr<Node> node) {
        node->parent = stack.back();
        stack.back()->children.push_back(std::move(node));
        return stack.back()->children.back().get();
    }

    void text(const std::string& content) {
        if (content.empty()) return;
        auto& kids = stack.back()->children;
        if (!kids.empty() && kids.back()->kind == Node::Text) {
            kids.back()->text += content;
            return;
        }
        auto node = std::make_unique<Node>();
        node->kind = Node::Text;
        node->text = content;
        append(std::move(node));
    }

    void close_open(const std::set<std::string>& targets, const std::set<std::string>& boundaries) {
        for (size_t i = stack.size(); i-- > 1;) {
            if (boundaries.count(stack[i]->tag)) return;
            if (targets.count(stack[i]->tag)) {
                stack.resize(i);
                return;
            }
        }
    }

    Node* open(const std::string& tag, std::map<std::string, std::string> attrs, bool self_closing) {
        if (tag == "li") close_open({"li"}, {"ul", "ol"});
        else if (tag == "td" || tag == "th") close_open({"td", "th"}, {"tr", "table"});
        else if (tag == "tr") close_open({"tr"}, {"table"});
        else if (tag == "dt" || tag == "dd") close_open({"dt", "dd"}, {"dl"});
        else if (tag == "option") close_open({"option"}, {"select"});
        if (closes_paragraph.count(tag) && stack.back()->tag == "p") stack.pop_back();

        auto node = std::make_unique<Node>();
        node->tag = tag;
        node->attrs = std::move(attrs);
        std::istringstream classes(node->attr("class"));
        for (std::string c; classes >> c;) node->classes.push_back(c);
        Node* added = append(std::move(node));
        if (!self_closing && !void_tags.count(tag)) stack.push_back(added);
        return added;
    }

    void close(const std::string& tag) {
        for (size_t i = stack.size(); i-- > 1;) {
            if (stack[i]->tag == tag) {
                stack.resize(i);
                return;
            }
        }
    }
};

}

std::string Node::attr(const std::string& name) const {
    auto it = attrs.find(name);
    return it == attrs.end() ? "" : it->second;
}

std::string decode_entities(const std::string& s) {
    static const std::map<std::string, std::string> named = {
        {"amp", "&"}, {"lt", "<"}, {"gt", ">"}, {"quot", "\""}, {"apos", "'"}, {"nbsp", " "},
        {"copy", "©"}, {"reg", "®"}, {"trade", "™"}, {"mdash", "—"}, {"ndash", "–"},
        {"hellip", "…"}, {"laquo", "«"}, {"raquo", "»"}, {"middot", "·"}, {"bull", "•"},
        {"lsquo", "‘"}, {"rsquo", "’"}, {"ldquo", "“"}, {"rdquo", "”"}, {"deg", "°"},
        {"euro", "€"}, {"times", "×"}, {"rarr", "→"}, {"larr", "←"},
        {"aacute", "á"}, {"eacute", "é"}, {"iacute", "í"}, {"oacute", "ó"}, {"uacute", "ú"},
        {"agrave", "à"}, {"acirc", "â"}, {"ecirc", "ê"}, {"ocirc", "ô"}, {"atilde", "ã"},
        {"otilde", "õ"}, {"ccedil", "ç"}, {"Aacute", "Á"}, {"Eacute", "É"}, {"Ccedil", "Ç"},
        {"Atilde", "Ã"}, {"uuml", "ü"}, {"ouml", "ö"}, {"auml", "ä"},
    };

    std::string out;
    for (size_t i = 0; i < s.size(); i++) {
        if (s[i] == '&') {
            size_t semi = s.find(';', i);
            if (semi != std::string::npos && semi - i <= 10) {
                std::string name = s.substr(i + 1, semi - i - 1);
                if (name.size() > 1 && name[0] == '#') {
                    bool hex = name[1] == 'x' || name[1] == 'X';
                    const char* digits = name.c_str() + (hex ? 2 : 1);
                    char* end = nullptr;
                    unsigned long cp = std::strtoul(digits, &end, hex ? 16 : 10);
                    if (*digits && *end == '\0' && cp > 0 && cp <= 0x10FFFF) {
                        out += encode_utf8(cp);
                        i = semi;
                        continue;
                    }
                } else if (auto it = named.find(name); it != named.end()) {
                    out += it->second;
                    i = semi;
                    continue;
                }
            }
        }
        out += s[i];
    }
    return out;
}

std::unique_ptr<Node> parse_html(const std::string& s) {
    TreeBuilder tree;
    size_t i = 0, n = s.size();

    auto starts_tag = [&](size_t at) {
        if (at + 1 >= n || s[at] != '<') return false;
        char next = s[at + 1];
        return std::isalpha(static_cast<unsigned char>(next)) || next == '/' || next == '!' || next == '?';
    };

    while (i < n) {
        if (!starts_tag(i)) {
            size_t end = i + 1;
            while (end < n && !starts_tag(end)) end++;
            tree.text(decode_entities(s.substr(i, end - i)));
            i = end;
            continue;
        }

        if (s.compare(i, 4, "<!--") == 0) {
            size_t end = s.find("-->", i + 4);
            i = end == std::string::npos ? n : end + 3;
            continue;
        }
        if (s[i + 1] == '!' || s[i + 1] == '?') {
            size_t end = s.find('>', i);
            i = end == std::string::npos ? n : end + 1;
            continue;
        }

        if (s[i + 1] == '/') {
            size_t j = i + 2;
            while (j < n && is_name_char(s[j])) j++;
            std::string tag = lower(s.substr(i + 2, j - i - 2));
            size_t end = s.find('>', j);
            i = end == std::string::npos ? n : end + 1;
            tree.close(tag);
            continue;
        }

        size_t j = i + 1;
        while (j < n && is_name_char(s[j])) j++;
        std::string tag = lower(s.substr(i + 1, j - i - 1));
        std::map<std::string, std::string> attrs;
        bool self_closing = false;
        while (j < n) {
            while (j < n && std::isspace(static_cast<unsigned char>(s[j]))) j++;
            if (j >= n) break;
            if (s[j] == '>') { j++; break; }
            if (s.compare(j, 2, "/>") == 0) { self_closing = true; j += 2; break; }
            size_t name_start = j;
            while (j < n && !std::isspace(static_cast<unsigned char>(s[j])) && s[j] != '=' && s[j] != '>' &&
                   s.compare(j, 2, "/>") != 0)
                j++;
            std::string name = lower(s.substr(name_start, j - name_start));
            if (name.empty()) { j++; continue; }
            std::string value;
            while (j < n && std::isspace(static_cast<unsigned char>(s[j]))) j++;
            if (j < n && s[j] == '=') {
                j++;
                while (j < n && std::isspace(static_cast<unsigned char>(s[j]))) j++;
                if (j < n && (s[j] == '"' || s[j] == '\'')) {
                    char quote = s[j++];
                    size_t end = s.find(quote, j);
                    if (end == std::string::npos) end = n;
                    value = s.substr(j, end - j);
                    j = end + 1;
                } else {
                    size_t start = j;
                    while (j < n && !std::isspace(static_cast<unsigned char>(s[j])) && s[j] != '>') j++;
                    value = s.substr(start, j - start);
                }
            }
            attrs[name] = decode_entities(value);
        }
        i = j;

        if (tag == "script" || tag == "style" || tag == "title" || tag == "textarea") {
            size_t end = i;
            std::string close = "</" + tag;
            while (end < n && lower(s.substr(end, close.size())) != close) end = s.find('<', end + 1);
            if (end == std::string::npos) end = n;
            if (tag != "script") {
                tree.open(tag, std::move(attrs), false);
                std::string raw = s.substr(i, end - i);
                tree.text(tag == "style" ? raw : decode_entities(raw));
                tree.close(tag);
            }
            size_t gt = s.find('>', end);
            i = gt == std::string::npos ? n : gt + 1;
            continue;
        }

        tree.open(tag, std::move(attrs), self_closing);
    }
    return std::move(tree.root);
}
