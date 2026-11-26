#include "../src/browser.h"

#include <iostream>
#include <stdexcept>

static int failures = 0;

#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::cerr << __FILE__ << ":" << __LINE__ << ": FAILED: " #cond "\n"; \
            failures++;                                                          \
        }                                                                        \
    } while (0)

static std::unique_ptr<Node> styled(const std::string& html, const std::string& css) {
    auto dom = parse_html(html);
    int order = 0;
    apply_styles(*dom, parse_css(css, order));
    return dom;
}

static void test_urls() {
    Url u = parse_url("https://Example.com:8443/a/b?x=1#frag");
    CHECK(u.scheme == "https");
    CHECK(u.host == "example.com");
    CHECK(u.port == 8443);
    CHECK(u.path == "/a/b?x=1");
    CHECK(parse_url("http://example.com").path == "/");
    CHECK(parse_url("http://example.com").str() == "http://example.com/");

    Url base = parse_url("https://e.com/dir/page.html?old=1");
    CHECK(resolve_url(base, "other.html").str() == "https://e.com/dir/other.html");
    CHECK(resolve_url(base, "../img/x.png").str() == "https://e.com/img/x.png");
    CHECK(resolve_url(base, "/root").str() == "https://e.com/root");
    CHECK(resolve_url(base, "//cdn.com/lib.css").str() == "https://cdn.com/lib.css");
    CHECK(resolve_url(base, "?q=2").str() == "https://e.com/dir/page.html?q=2");
    CHECK(resolve_url(base, "sub/./a/../b.html#top").str() == "https://e.com/dir/sub/b.html");
    CHECK(resolve_url(base, "HTTP://Other.org/x").str() == "http://other.org/x");

    bool threw = false;
    try {
        resolve_url(base, "mailto:someone@example.com");
    } catch (const std::runtime_error&) {
        threw = true;
    }
    CHECK(threw);
}

static void test_http_helpers() {
    CHECK(decode_chunked("4\r\nWiki\r\n5;ext=1\r\npedia\r\n0\r\n\r\n") == "Wikipedia");
    CHECK(to_utf8("caf\xE9", "text/html; charset=ISO-8859-1") == "caf\xC3\xA9");
    CHECK(to_utf8("caf\xC3\xA9", "text/html; charset=utf-8") == "caf\xC3\xA9");
}

static void test_html() {
    CHECK(decode_entities("a &amp; b &lt;c&gt; &#65;&#x42; &bogus; &") == "a & b <c> AB &bogus; &");
    CHECK(decode_entities("&ccedil;&atilde;o") == "\xC3\xA7\xC3\xA3o");

    auto dom = parse_html("<p>one<p>two<ul><li>a<li>b</ul>");
    CHECK(dom->children.size() == 3);
    CHECK(dom->children[0]->tag == "p");
    CHECK(dom->children[1]->tag == "p");
    CHECK(dom->children[2]->tag == "ul");
    CHECK(dom->children[2]->children.size() == 2);

    dom = parse_html("<div><b>x</div>y");
    CHECK(dom->children.size() == 2);
    CHECK(dom->children[1]->kind == Node::Text && dom->children[1]->text == "y");

    dom = parse_html("<script>if (a<b) { x('</p>') }</script><P CLASS='a b' data-x=1>hi<br/>there</P>");
    CHECK(dom->children.size() == 1);
    const Node& p = *dom->children[0];
    CHECK(p.tag == "p");
    CHECK(p.classes.size() == 2 && p.classes[1] == "b");
    CHECK(p.attr("data-x") == "1");
    CHECK(p.children.size() == 3 && p.children[1]->tag == "br");

    dom = parse_html("<!DOCTYPE html><!-- note --><a href=\"/x?a=1&amp;b=2\">link</a> 1 < 2");
    CHECK(dom->children[0]->attr("href") == "/x?a=1&b=2");
    CHECK(dom->children[1]->text == " 1 < 2");

    dom = parse_html("<table><tr><td>a<td>b<tr><td>c</table>");
    const Node& table = *dom->children[0];
    CHECK(table.children.size() == 2);
    CHECK(table.children[0]->children.size() == 2);
}

static void test_css() {
    auto dom = styled("<div id=main><p class=note>x</p></div>",
                      "p { color: red } .note { color: #00ff00 } #main p { color: blue }");
    const Style& p = dom->children[0]->children[0]->style;
    CHECK(p.color.r == 0 && p.color.g == 0 && p.color.b == 255);

    dom = styled("<p class=note style='color: rgb(1, 2, 3)'>x</p>", ".note { color: red !important }");
    const Style& inline_wins = dom->children[0]->style;
    CHECK(inline_wins.color.r == 1 && inline_wins.color.g == 2 && inline_wins.color.b == 3);

    dom = styled("<div><span>x</span></div>", "div { color: #123; font-size: 20px } span { font-size: 1.5em }");
    const Style& span = dom->children[0]->children[0]->style;
    CHECK(span.color.r == 0x11 && span.color.g == 0x22 && span.color.b == 0x33);
    CHECK(span.font_size == 30);

    dom = styled("<div>x</div>", "div { margin: 1px 2px 3px; padding: 4px; border: 2px solid red; display: block }");
    const Style& div = dom->children[0]->style;
    CHECK(div.margin[0] == 1 && div.margin[1] == 2 && div.margin[2] == 3 && div.margin[3] == 2);
    CHECK(div.padding[3] == 4);
    CHECK(div.border[0] == 2 && div.border_color.r == 255);
    CHECK(div.display == Display::Block);

    dom = styled("<a>x</a><b>y</b>", "a:hover { color: red } @media (max-width: 600px) { b { color: red } } b { color: blue }");
    CHECK(dom->children[0]->style.color.r == 0);
    CHECK(dom->children[1]->style.color.b == 255);

    dom = styled("<ul><li><a class=x>x</a></li></ul>", "ul a.x { font-weight: bold } li.y a { font-style: italic }");
    const Style& a = dom->children[0]->children[0]->children[0]->style;
    CHECK(a.bold);
    CHECK(!a.italic);

    dom = styled("<div><p><span>x</span></p><span>y</span></div>", "div > span { font-weight: bold }");
    CHECK(!dom->children[0]->children[0]->children[0]->style.bold);
    CHECK(dom->children[0]->children[1]->style.bold);

    dom = styled("<p>x</p>",
                 "@media screen and (min-width: 600px) { p { font-weight: bold } }"
                 "@media (max-width: 600px) { p { font-style: italic } }"
                 "@media print { p { color: red } }");
    CHECK(dom->children[0]->style.bold);
    CHECK(!dom->children[0]->style.italic);
    CHECK(dom->children[0]->style.color.r == 0);

    dom = styled("<td align=right bgcolor=#ff6600 width=40>x</td>", "");
    const Style& td = dom->children[0]->style;
    CHECK(td.text_align == "right");
    CHECK(td.background.r == 255 && td.background.g == 0x66);
    CHECK(td.width == 40);

    dom = styled("<ul class=plain><li>x</li></ul><ol><li>y</li></ol>", ".plain { list-style: none }");
    CHECK(dom->children[0]->children[0]->style.no_marker);
    CHECK(!dom->children[1]->children[0]->style.no_marker);
}

int main() {
    test_urls();
    test_http_helpers();
    test_html();
    test_css();
    if (failures) {
        std::cerr << failures << " check(s) failed\n";
        return 1;
    }
    std::cout << "all tests passed\n";
    return 0;
}
