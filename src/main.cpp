#include "browser.h"

#include <SDL.h>
#include <SDL_ttf.h>

#include <algorithm>
#include <cctype>
#include <climits>
#include <cstdlib>
#include <filesystem>
#include <functional>
#include <iostream>

namespace {

const int bar_height = 40;
const int back_width = 36;
const char* const font_dir = "/usr/share/fonts/truetype/dejavu/";

const char* const welcome_page = R"(<html><head><title>tiny-browser</title></head><body>
<h1>tiny-browser</h1>
<p>Click the address bar (or press <b>Ctrl+L</b>), type a URL and press <b>Enter</b>.</p>
<ul>
<li>Scroll with the mouse wheel, arrow keys, <b>Page Up</b>/<b>Page Down</b>, <b>Home</b> and <b>End</b>.</li>
<li>Go back with the <b>&larr;</b> button, <b>Backspace</b> or <b>Alt+Left</b>.</li>
<li>Reload with <b>F5</b> or <b>Ctrl+R</b>.</li>
</ul>
<p>Try <a href="https://example.com/">https://example.com/</a> or
<a href="https://info.cern.ch/hypertext/WWW/TheProject.html">the first website</a>.</p>
</body></html>)";

std::map<FontKey, TTF_Font*> fonts;

TTF_Font* font(const FontKey& key) {
    auto it = fonts.find(key);
    if (it != fonts.end()) return it->second;
    std::string file = key.mono ? "DejaVuSansMono" : "DejaVuSans";
    if (key.bold && key.italic) file += "-BoldOblique";
    else if (key.bold) file += "-Bold";
    else if (key.italic) file += "-Oblique";
    TTF_Font* f = TTF_OpenFont((font_dir + file + ".ttf").c_str(), std::clamp(key.size, 6, 96));
    if (!f) {
        std::cerr << "tiny-browser: cannot load font " << file << ": " << TTF_GetError() << "\n";
        std::exit(1);
    }
    fonts[key] = f;
    return f;
}

std::string lower(std::string s) {
    for (auto& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string escape_html(const std::string& s) {
    std::string out;
    for (char c : s) {
        if (c == '<') out += "&lt;";
        else if (c == '>') out += "&gt;";
        else if (c == '&') out += "&amp;";
        else out += c;
    }
    return out;
}

const Node* find_tag(const Node& n, const std::string& tag) {
    if (n.kind == Node::Element && n.tag == tag) return &n;
    for (const auto& child : n.children)
        if (const Node* found = find_tag(*child, tag)) return found;
    return nullptr;
}

std::string text_of(const Node& n) {
    if (n.kind == Node::Text) return n.text;
    std::string out;
    for (const auto& child : n.children) out += text_of(*child);
    return out;
}

Url to_url(const std::string& typed) {
    if (typed.find("://") != std::string::npos) return parse_url(typed);
    std::error_code ec;
    if (std::filesystem::exists(typed, ec)) return parse_url("file://" + std::filesystem::absolute(typed).string());
    return parse_url("https://" + typed);
}

struct Browser {
    SDL_Window* window = nullptr;
    SDL_Renderer* renderer = nullptr;
    int width = 1024, height = 768;

    Url url;
    bool has_url = false;
    std::vector<std::string> history;
    std::unique_ptr<Node> dom;
    Page page;
    std::vector<SDL_Texture*> textures;
    int scroll = 0;

    std::string address;
    bool editing = false;

    void show(const std::string& html, const std::function<std::string(const Url&)>& fetch_css) {
        dom = parse_html(html);
        int order = 0;
        std::vector<Rule> rules = parse_css(default_css, order);
        int stylesheets = 0;
        std::function<void(const Node&)> collect = [&](const Node& n) {
            if (n.kind != Node::Element) return;
            if (n.tag == "style") {
                auto more = parse_css(text_of(n), order);
                rules.insert(rules.end(), more.begin(), more.end());
            } else if (n.tag == "link" && lower(n.attr("rel")).find("stylesheet") != std::string::npos &&
                       !n.attr("href").empty() && has_url && stylesheets < 10) {
                stylesheets++;
                try {
                    auto more = parse_css(fetch_css(resolve_url(url, n.attr("href"))), order);
                    rules.insert(rules.end(), more.begin(), more.end());
                } catch (const std::exception&) {
                }
            }
            for (const auto& child : n.children) collect(*child);
        };
        collect(*dom);
        apply_styles(*dom, rules);

        const Node* title = find_tag(*dom, "title");
        std::string title_text = title ? text_of(*title) : "";
        SDL_SetWindowTitle(window, (title_text.empty() ? std::string("tiny-browser") : title_text + " - tiny-browser").c_str());
        scroll = 0;
        relayout();
    }

    void load(const std::string& typed, bool record = true) {
        address = typed;
        editing = false;
        SDL_StopTextInput();
        page = {};
        draw("Loading...");

        try {
            Url target = to_url(typed);
            Response r = fetch(target);
            std::string type = lower(r.headers["content-type"]);
            std::string body = to_utf8(r.body, type);
            std::string html;
            if (type.empty() || type.find("html") != std::string::npos) html = body;
            else if (type.compare(0, 5, "text/") == 0) html = "<pre>" + escape_html(body) + "</pre>";
            else html = "<h1>Unsupported content</h1><p>This page is <code>" + escape_html(type) + "</code>.</p>";

            url = r.url;
            has_url = true;
            address = url.str();
            if (record && (history.empty() || history.back() != address)) history.push_back(address);
            show(html, [](const Url& u) {
                Response css = fetch(u);
                return to_utf8(css.body, css.headers["content-type"]);
            });
        } catch (const std::exception& e) {
            show("<h1>Could not load this page</h1><p>" + escape_html(e.what()) + "</p>", nullptr);
        }
    }

    void back() {
        if (history.size() < 2) return;
        history.pop_back();
        load(history.back(), false);
    }

    void free_textures() {
        for (SDL_Texture* t : textures)
            if (t) SDL_DestroyTexture(t);
        textures.clear();
    }

    void relayout() {
        free_textures();
        if (dom) page = layout(*dom, width - 12);
        textures.assign(page.cmds.size(), nullptr);
        clamp_scroll();
    }

    void clamp_scroll() {
        int max_scroll = std::max(page.height - (height - bar_height), 0);
        scroll = std::clamp(scroll, 0, max_scroll);
    }

    void set_color(Color c) { SDL_SetRenderDrawColor(renderer, c.r, c.g, c.b, c.a); }

    void fill(int x, int y, int w, int h, Color c) {
        set_color(c);
        SDL_Rect r{x, y, w, h};
        SDL_RenderFillRect(renderer, &r);
    }

    void draw_text(const std::string& text, int x, int y, Color color, const FontKey& key) {
        if (text.empty()) return;
        SDL_Surface* surface = TTF_RenderUTF8_Blended(font(key), text.c_str(), {color.r, color.g, color.b, 255});
        if (!surface) return;
        SDL_Texture* texture = SDL_CreateTextureFromSurface(renderer, surface);
        SDL_Rect dst{x, y, surface->w, surface->h};
        SDL_RenderCopy(renderer, texture, nullptr, &dst);
        SDL_DestroyTexture(texture);
        SDL_FreeSurface(surface);
    }

    void draw(const std::string& status = "") {
        fill(0, 0, width, height, {255, 255, 255, 255});

        for (size_t i = 0; i < page.cmds.size(); i++) {
            const DrawCmd& cmd = page.cmds[i];
            int y = cmd.y - scroll + bar_height;
            if (y + cmd.h < bar_height || y > height) continue;
            if (cmd.kind == DrawCmd::Fill) {
                fill(cmd.x, y, cmd.w, cmd.h, cmd.color);
                continue;
            }
            if (!textures[i]) {
                Color c = cmd.color;
                SDL_Surface* s = TTF_RenderUTF8_Blended(font(cmd.font), cmd.text.c_str(), {c.r, c.g, c.b, 255});
                if (!s) continue;
                textures[i] = SDL_CreateTextureFromSurface(renderer, s);
                SDL_FreeSurface(s);
            }
            int tw = 0, th = 0;
            SDL_QueryTexture(textures[i], nullptr, nullptr, &tw, &th);
            SDL_Rect dst{cmd.x, y, tw, th};
            SDL_RenderCopy(renderer, textures[i], nullptr, &dst);
        }

        int view = height - bar_height;
        if (page.height > view) {
            int thumb = std::max(view * view / page.height, 20);
            int top = bar_height + (view - thumb) * scroll / std::max(page.height - view, 1);
            fill(width - 6, top, 4, thumb, {160, 160, 160, 255});
        }

        FontKey ui{15, false, false, false};
        fill(0, 0, width, bar_height, {235, 235, 235, 255});
        fill(0, bar_height - 1, width, 1, {190, 190, 190, 255});
        draw_text("←", 10, 9, history.size() > 1 ? Color{40, 40, 40, 255} : Color{170, 170, 170, 255}, ui);
        fill(back_width, 6, width - back_width - 8, bar_height - 12, {255, 255, 255, 255});
        Color frame = editing ? Color{70, 130, 230, 255} : Color{190, 190, 190, 255};
        fill(back_width, 6, width - back_width - 8, 1, frame);
        fill(back_width, bar_height - 7, width - back_width - 8, 1, frame);
        std::string shown = status.empty() ? address : status;
        draw_text(shown, back_width + 8, 11, {30, 30, 30, 255}, ui);
        if (editing) fill(back_width + 8 + text_width(address, ui) + 1, 11, 1, 18, {30, 30, 30, 255});

        SDL_RenderPresent(renderer);
    }

    void click(int x, int y) {
        if (y < bar_height) {
            if (x < back_width) {
                back();
            } else {
                editing = true;
                SDL_StartTextInput();
            }
            return;
        }
        editing = false;
        SDL_StopTextInput();
        int page_y = y - bar_height + scroll;
        for (const auto& link : page.links) {
            if (x < link.x || x >= link.x + link.w || page_y < link.y || page_y >= link.y + link.h) continue;
            if (link.href[0] == '#') {
                scroll = 0;
                return;
            }
            try {
                load(has_url ? resolve_url(url, link.href).str() : link.href);
            } catch (const std::exception& e) {
                show("<h1>Cannot open this link</h1><p>" + escape_html(e.what()) + "</p>", nullptr);
            }
            return;
        }
    }

    void key(const SDL_Keysym& k) {
        bool ctrl = k.mod & KMOD_CTRL;
        if (editing) {
            if (k.sym == SDLK_BACKSPACE) {
                while (!address.empty() && (static_cast<unsigned char>(address.back()) & 0xC0) == 0x80) address.pop_back();
                if (!address.empty()) address.pop_back();
            } else if (k.sym == SDLK_RETURN || k.sym == SDLK_KP_ENTER) {
                if (!address.empty()) load(address);
            } else if (k.sym == SDLK_ESCAPE) {
                editing = false;
                SDL_StopTextInput();
                address = has_url ? url.str() : "";
            }
            return;
        }
        int view = height - bar_height;
        switch (k.sym) {
        case SDLK_DOWN: scroll += 40; break;
        case SDLK_UP: scroll -= 40; break;
        case SDLK_PAGEDOWN: case SDLK_SPACE: scroll += view - 40; break;
        case SDLK_PAGEUP: scroll -= view - 40; break;
        case SDLK_HOME: scroll = 0; break;
        case SDLK_END: scroll = INT_MAX / 2; break;
        case SDLK_BACKSPACE: back(); break;
        case SDLK_LEFT: if (k.mod & KMOD_ALT) back(); break;
        case SDLK_F5: if (has_url) load(url.str(), false); break;
        case SDLK_r: if (ctrl && has_url) load(url.str(), false); break;
        case SDLK_l:
            if (ctrl) {
                editing = true;
                address.clear();
                SDL_StartTextInput();
            }
            break;
        default: break;
        }
        clamp_scroll();
    }

    void run() {
        for (;;) {
            draw();
            SDL_Event e;
            if (!SDL_WaitEvent(&e)) return;
            do {
                switch (e.type) {
                case SDL_QUIT:
                    return;
                case SDL_WINDOWEVENT:
                    if (e.window.event == SDL_WINDOWEVENT_SIZE_CHANGED) {
                        width = e.window.data1;
                        height = e.window.data2;
                        relayout();
                    }
                    break;
                case SDL_MOUSEWHEEL:
                    scroll -= e.wheel.y * 60;
                    clamp_scroll();
                    break;
                case SDL_MOUSEBUTTONDOWN:
                    if (e.button.button == SDL_BUTTON_LEFT) click(e.button.x, e.button.y);
                    break;
                case SDL_TEXTINPUT:
                    if (editing) address += e.text.text;
                    break;
                case SDL_KEYDOWN:
                    key(e.key.keysym);
                    break;
                }
            } while (SDL_PollEvent(&e));
        }
    }

    bool screenshot(const std::string& path) {
        draw();
        SDL_Surface* s = SDL_CreateRGBSurfaceWithFormat(0, width, height, 32, SDL_PIXELFORMAT_ARGB8888);
        SDL_RenderReadPixels(renderer, nullptr, SDL_PIXELFORMAT_ARGB8888, s->pixels, s->pitch);
        bool ok = SDL_SaveBMP(s, path.c_str()) == 0;
        SDL_FreeSurface(s);
        return ok;
    }
};

}

int text_width(const std::string& text, const FontKey& key) {
    int w = 0, h = 0;
    TTF_SizeUTF8(font(key), text.c_str(), &w, &h);
    return w;
}

int line_height(const FontKey& key) { return TTF_FontLineSkip(font(key)); }

int font_ascent(const FontKey& key) { return TTF_FontAscent(font(key)); }

int main(int argc, char** argv) {
    std::string start, screenshot_path;
    for (int i = 1; i < argc; i++) {
        std::string arg = argv[i];
        if (arg == "--screenshot" && i + 1 < argc) screenshot_path = argv[++i];
        else if (arg[0] == '-') {
            std::cerr << "usage: tiny-browser [--screenshot file.bmp] [url or file]\n";
            return 2;
        } else start = arg;
    }

    if (SDL_Init(SDL_INIT_VIDEO) != 0 || TTF_Init() != 0) {
        std::cerr << "tiny-browser: cannot initialize SDL: " << SDL_GetError() << "\n";
        return 1;
    }
    SDL_StartTextInput();
    SDL_StopTextInput();

    Browser b;
    b.window = SDL_CreateWindow("tiny-browser", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, b.width, b.height,
                                SDL_WINDOW_RESIZABLE);
    b.renderer = b.window ? SDL_CreateRenderer(b.window, -1, 0) : nullptr;
    if (!b.renderer) {
        std::cerr << "tiny-browser: cannot create window: " << SDL_GetError() << "\n";
        return 1;
    }
    SDL_SetRenderDrawBlendMode(b.renderer, SDL_BLENDMODE_BLEND);

    if (start.empty()) {
        b.show(welcome_page, nullptr);
        b.editing = true;
        SDL_StartTextInput();
    } else {
        b.load(start);
    }

    int status = 0;
    if (!screenshot_path.empty()) status = b.screenshot(screenshot_path) ? 0 : 1;
    else b.run();

    b.free_textures();
    for (auto& [key, f] : fonts) TTF_CloseFont(f);
    SDL_DestroyRenderer(b.renderer);
    SDL_DestroyWindow(b.window);
    TTF_Quit();
    SDL_Quit();
    return status;
}
