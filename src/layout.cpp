#include "browser.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <map>

namespace {

bool is_block(const Node& n) {
    return n.kind == Node::Element && n.style.display != Display::Inline && n.style.display != Display::None;
}

bool is_space(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f'; }

FontKey font_of(const Style& s) { return {s.font_size, s.bold, s.italic, s.mono}; }

struct Word {
    std::string text;
    FontKey font;
    Color color;
    bool underline;
    int x, width;
    std::string href;
};

struct Layout {
    Page page;

    void fill(int x, int y, int w, int h, Color c) {
        if (c.a == 0 || w <= 0 || h <= 0) return;
        page.cmds.push_back({DrawCmd::Fill, x, y, w, h, c, "", {}});
    }

    int block(Node& n, int x, int y, int avail) {
        const Style& s = n.style;
        int horizontal = s.border[1] + s.border[3] + s.padding[1] + s.padding[3];
        int max_content = std::max(avail - s.margin[1] - s.margin[3] - horizontal, 0);
        int w = max_content;
        if (s.width >= 0) w = std::min(s.width, max_content);
        if (s.max_width >= 0) w = std::min(w, s.max_width);

        int box_x = x + s.margin[3];
        if (s.margin_auto && w < max_content) box_x = x + (avail - w - horizontal) / 2;

        size_t background_at = page.cmds.size();
        int cx = box_x + s.border[3] + s.padding[3];
        int cy = y + s.border[0] + s.padding[0];
        int content_h = s.display == Display::TableRow ? row(n, cx, cy, w) : content(n, cx, cy, w);
        int h = s.border[0] + s.padding[0] + content_h + s.padding[2] + s.border[2];
        int box_w = w + horizontal;

        if (s.background.a) {
            page.cmds.insert(page.cmds.begin() + static_cast<long>(background_at),
                             {DrawCmd::Fill, box_x, y, box_w, h, s.background, "", {}});
        }
        fill(box_x, y, box_w, s.border[0], s.border_color);
        fill(box_x, y + h - s.border[2], box_w, s.border[2], s.border_color);
        fill(box_x, y, s.border[3], h, s.border_color);
        fill(box_x + box_w - s.border[1], y, s.border[1], h, s.border_color);

        if (s.display == Display::ListItem && !s.no_marker) marker(n, cx, cy);
        return h;
    }

    void marker(const Node& n, int x, int y) {
        std::string text = "•";
        if (n.parent && n.parent->tag == "ol") {
            int index = 0;
            for (const auto& sibling : n.parent->children) {
                if (sibling->kind == Node::Element && sibling->tag == "li") index++;
                if (sibling.get() == &n) break;
            }
            text = std::to_string(index) + ".";
        }
        FontKey f = font_of(n.style);
        int w = text_width(text, f);
        page.cmds.push_back({DrawCmd::Text, x - w - 6, y, w, line_height(f), n.style.color, text, f});
    }

    std::map<const Node*, std::vector<int>> table_columns;

    static int span_of(const Node& cell) { return std::max(std::atoi(cell.attr("colspan").c_str()), 1); }

    static std::vector<Node*> cells_of(Node& row) {
        std::vector<Node*> cells;
        for (auto& child : row.children)
            if (is_block(*child)) cells.push_back(child.get());
        return cells;
    }

    static void collect_rows(Node& n, std::vector<Node*>& rows) {
        for (auto& child : n.children) {
            if (child->kind != Node::Element) continue;
            if (child->style.display == Display::TableRow) rows.push_back(child.get());
            else if (child->tag == "thead" || child->tag == "tbody" || child->tag == "tfoot") collect_rows(*child, rows);
        }
    }

    static int intrinsic(const Node& n, const Style& inherited) {
        if (n.kind == Node::Text) {
            std::string collapsed;
            for (char c : n.text) {
                if (!is_space(c)) collapsed += c;
                else if (collapsed.empty() || collapsed.back() != ' ') collapsed += ' ';
            }
            return collapsed.empty() ? 0 : text_width(collapsed, font_of(inherited));
        }
        const Style& s = n.style;
        if (s.display == Display::None) return 0;
        int extra = s.margin[1] + s.margin[3] + s.padding[1] + s.padding[3] + s.border[1] + s.border[3];
        if (s.width >= 0) return s.width + extra;
        if (n.tag == "img") return n.attr("alt").empty() ? 0 : text_width("[" + n.attr("alt") + "]", font_of(s));
        int best = 0, run = 0;
        for (const auto& child : n.children) {
            if (is_block(*child)) {
                best = std::max({best, run, intrinsic(*child, s)});
                run = 0;
            } else {
                run += intrinsic(*child, s);
            }
        }
        return std::max(best, run) + extra;
    }

    const std::vector<int>& columns(Node& table, int w) {
        auto it = table_columns.find(&table);
        if (it != table_columns.end()) return it->second;

        std::vector<Node*> rows;
        collect_rows(table, rows);
        std::vector<int> preferred;
        for (Node* r : rows) {
            size_t col = 0;
            for (Node* cell : cells_of(*r)) {
                int span = span_of(*cell);
                if (preferred.size() < col + span) preferred.resize(col + span, 0);
                if (span == 1) preferred[col] = std::max(preferred[col], intrinsic(*cell, r->style));
                col += span;
            }
        }
        long total = 0;
        for (int p : preferred) total += p;
        std::vector<int> widths(preferred.size(), 0);
        for (size_t c = 0; c < preferred.size(); c++) {
            if (total == 0) widths[c] = w / static_cast<int>(preferred.size());
            else if (total <= w) widths[c] = preferred[c] + static_cast<int>((w - total) * preferred[c] / total);
            else widths[c] = static_cast<int>(preferred[c] * static_cast<long>(w) / total);
        }
        return table_columns[&table] = widths;
    }

    int row(Node& n, int x, int y, int w) {
        std::vector<Node*> cells = cells_of(n);
        if (cells.empty()) return 0;
        Node* table = n.parent;
        while (table && table->parent && table->tag != "table") table = table->parent;
        const std::vector<int>& widths = columns(table ? *table : n, w);

        int h = 0, cx = x;
        size_t col = 0;
        for (size_t i = 0; i < cells.size(); i++) {
            int span = span_of(*cells[i]);
            int cw = 0;
            if (i + 1 == cells.size()) cw = x + w - cx;
            else for (int k = 0; k < span && col + k < widths.size(); k++) cw += widths[col + k];
            h = std::max(h, block(*cells[i], cx, y, std::max(cw, 0)));
            cx += cw;
            col += span;
        }
        return h;
    }

    int content(Node& n, int x, int y, int w) {
        bool has_block = std::any_of(n.children.begin(), n.children.end(), [](const auto& c) { return is_block(*c); });
        if (!has_block) {
            std::vector<Node*> all;
            for (auto& child : n.children) all.push_back(child.get());
            return inline_run(all, n.style, x, y, w);
        }

        int cursor = y, pending_margin = 0;
        std::vector<Node*> run;
        auto flush_run = [&]() {
            if (run.empty()) return;
            int h = inline_run(run, n.style, x, cursor + pending_margin, w);
            if (h > 0) {
                cursor += pending_margin + h;
                pending_margin = 0;
            }
            run.clear();
        };

        for (auto& child : n.children) {
            if (child->kind == Node::Element && child->style.display == Display::None) continue;
            if (!is_block(*child)) {
                run.push_back(child.get());
                continue;
            }
            flush_run();
            const Style& cs = child->style;
            int top = cursor + std::max(pending_margin, cs.margin[0]);
            cursor = top + block(*child, x, top, w);
            pending_margin = cs.margin[2];
        }
        flush_run();
        return cursor + pending_margin - y;
    }

    struct Inline {
        Layout& layout;
        int x0, y, w;
        std::string align;
        FontKey base_font;
        std::vector<Word> line;
        int cursor = 0;
        bool pending_space = false;

        void place(const std::string& text, const Style& s, const std::string& href) {
            FontKey f = font_of(s);
            int width = text_width(text, f);
            int space = pending_space && !line.empty() ? text_width(" ", f) : 0;
            if (!line.empty() && cursor + space + width > w) {
                flush(false);
                space = 0;
            }
            line.push_back({text, f, s.color, s.underline, cursor + space, width, href});
            cursor += space + width;
            pending_space = false;
        }

        void flush(bool force) {
            if (line.empty()) {
                if (force) y += line_height(base_font);
                return;
            }
            int ascent = 0, descent = 0;
            for (const auto& word : line) {
                ascent = std::max(ascent, font_ascent(word.font));
                descent = std::max(descent, line_height(word.font) - font_ascent(word.font));
            }
            int shift = align == "center" ? (w - cursor) / 2 : align == "right" ? w - cursor : 0;
            shift = std::max(shift, 0);
            int baseline = y + ascent;
            for (size_t i = 0; i < line.size(); i++) {
                const Word& word = line[i];
                int wx = x0 + word.x + shift;
                int wy = baseline - font_ascent(word.font);
                int wh = line_height(word.font);
                layout.page.cmds.push_back({DrawCmd::Text, wx, wy, word.width, wh, word.color, word.text, word.font});
                if (word.underline) {
                    int ux = wx;
                    if (i > 0 && line[i - 1].underline && line[i - 1].href == word.href)
                        ux = x0 + line[i - 1].x + line[i - 1].width + shift;
                    layout.fill(ux, baseline + 2, wx + word.width - ux, 1, word.color);
                }
                if (!word.href.empty()) layout.page.links.push_back({wx, wy, word.width, wh, word.href});
            }
            y += ascent + descent;
            line.clear();
            cursor = 0;
        }

        void text(const std::string& t, const Style& s, const std::string& href) {
            if (s.pre) {
                size_t start = 0;
                for (;;) {
                    size_t nl = t.find('\n', start);
                    std::string segment = t.substr(start, nl == std::string::npos ? std::string::npos : nl - start);
                    std::string expanded;
                    for (char c : segment) expanded += c == '\t' ? std::string("    ") : std::string(1, c);
                    if (!expanded.empty()) {
                        pending_space = false;
                        place(expanded, s, href);
                    }
                    if (nl == std::string::npos) break;
                    flush(true);
                    start = nl + 1;
                }
                return;
            }
            size_t i = 0;
            while (i < t.size()) {
                if (is_space(t[i])) {
                    pending_space = true;
                    i++;
                    continue;
                }
                size_t j = i;
                while (j < t.size() && !is_space(t[j])) j++;
                place(t.substr(i, j - i), s, href);
                i = j;
            }
        }

        void walk(const Node& n, const Style& s, const std::string& href) {
            if (n.kind == Node::Text) {
                text(n.text, s, href);
                return;
            }
            if (n.style.display == Display::None) return;
            if (n.tag == "br") {
                flush(true);
                pending_space = false;
                return;
            }
            if (n.tag == "img" && !n.attr("alt").empty()) {
                place("[" + n.attr("alt") + "]", n.style, href);
                return;
            }
            std::string link = n.tag == "a" && !n.attr("href").empty() ? n.attr("href") : href;
            const Style& st = n.style;
            cursor += st.margin[3] + st.padding[3] + st.border[3];
            for (const auto& child : n.children) walk(*child, n.style, link);
            cursor += st.margin[1] + st.padding[1] + st.border[1];
        }
    };

    int inline_run(const std::vector<Node*>& nodes, const Style& container, int x, int y, int w) {
        Inline in{*this, x, y, w, container.text_align, font_of(container), {}, 0, false};
        std::string href;
        for (const Node* p = nodes.empty() ? nullptr : nodes.front()->parent; p; p = p->parent)
            if (p->tag == "a" && !p->attr("href").empty()) {
                href = p->attr("href");
                break;
            }
        for (Node* n : nodes) in.walk(*n, container, href);
        in.flush(false);
        return in.y - y;
    }
};

}

Page layout(Node& root, int width) {
    Layout l;
    l.page.height = l.block(root, 0, 0, width);
    return std::move(l.page);
}
