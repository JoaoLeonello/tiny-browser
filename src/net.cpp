#include "browser.h"

#include <netdb.h>
#include <openssl/err.h>
#include <openssl/ssl.h>
#include <openssl/x509v3.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#include <cctype>
#include <fstream>
#include <sstream>
#include <stdexcept>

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

bool ends_with(const std::string& s, const std::string& suffix) {
    return s.size() >= suffix.size() && s.compare(s.size() - suffix.size(), suffix.size(), suffix) == 0;
}

std::string normalize_path(const std::string& path) {
    size_t q = path.find('?');
    std::string p = path.substr(0, q);
    std::string query = q == std::string::npos ? "" : path.substr(q);
    bool trailing = ends_with(p, "/") || ends_with(p, "/.") || ends_with(p, "/..");

    std::vector<std::string> parts;
    std::stringstream ss(p);
    std::string seg;
    while (std::getline(ss, seg, '/')) {
        if (seg == "..") {
            if (!parts.empty()) parts.pop_back();
        } else if (seg != "." && !seg.empty()) {
            parts.push_back(seg);
        }
    }
    std::string out;
    for (const auto& part : parts) out += "/" + part;
    if (out.empty()) out = "/";
    else if (trailing) out += "/";
    return out + query;
}

struct Connection {
    int fd = -1;
    SSL_CTX* ctx = nullptr;
    SSL* ssl = nullptr;

    ~Connection() {
        if (ssl) SSL_free(ssl);
        if (ctx) SSL_CTX_free(ctx);
        if (fd >= 0) close(fd);
    }

    void open(const Url& url) {
        addrinfo hints{};
        hints.ai_family = AF_UNSPEC;
        hints.ai_socktype = SOCK_STREAM;
        addrinfo* res = nullptr;
        int rc = getaddrinfo(url.host.c_str(), std::to_string(url.port).c_str(), &hints, &res);
        if (rc != 0) throw std::runtime_error("cannot resolve " + url.host + ": " + gai_strerror(rc));
        for (addrinfo* p = res; p; p = p->ai_next) {
            fd = socket(p->ai_family, p->ai_socktype, p->ai_protocol);
            if (fd < 0) continue;
            timeval timeout{10, 0};
            setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof timeout);
            setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof timeout);
            if (connect(fd, p->ai_addr, p->ai_addrlen) == 0) break;
            close(fd);
            fd = -1;
        }
        freeaddrinfo(res);
        if (fd < 0) throw std::runtime_error("cannot connect to " + url.host);

        if (url.scheme != "https") return;
        ctx = SSL_CTX_new(TLS_client_method());
        SSL_CTX_set_default_verify_paths(ctx);
        SSL_CTX_set_verify(ctx, SSL_VERIFY_PEER, nullptr);
        ssl = SSL_new(ctx);
        SSL_set_fd(ssl, fd);
        SSL_set_tlsext_host_name(ssl, url.host.c_str());
        SSL_set1_host(ssl, url.host.c_str());
        if (SSL_connect(ssl) != 1) {
            long verify = SSL_get_verify_result(ssl);
            std::string reason = verify != X509_V_OK ? X509_verify_cert_error_string(verify)
                                                     : ERR_error_string(ERR_get_error(), nullptr);
            throw std::runtime_error("TLS handshake with " + url.host + " failed: " + reason);
        }
    }

    void write_all(const std::string& data) {
        size_t sent = 0;
        while (sent < data.size()) {
            long n = ssl ? SSL_write(ssl, data.data() + sent, static_cast<int>(data.size() - sent))
                         : send(fd, data.data() + sent, data.size() - sent, 0);
            if (n <= 0) throw std::runtime_error("connection closed while sending request");
            sent += static_cast<size_t>(n);
        }
    }

    std::string read_all() {
        std::string out;
        char buf[16384];
        for (;;) {
            long n = ssl ? SSL_read(ssl, buf, sizeof buf) : recv(fd, buf, sizeof buf, 0);
            if (n <= 0) break;
            out.append(buf, static_cast<size_t>(n));
        }
        return out;
    }
};

Response fetch_file(const Url& url) {
    std::ifstream file(url.path, std::ios::binary);
    if (!file) throw std::runtime_error("cannot open file " + url.path);
    std::stringstream ss;
    ss << file.rdbuf();
    Response r;
    r.status = 200;
    r.body = ss.str();
    std::string path = lower(url.path);
    bool html = ends_with(path, ".html") || ends_with(path, ".htm");
    r.headers["content-type"] = html ? "text/html" : ends_with(path, ".css") ? "text/css" : "text/plain";
    return r;
}

Response fetch_once(const Url& url) {
    if (url.scheme == "file") return fetch_file(url);

    Connection conn;
    conn.open(url);
    bool default_port = url.port == (url.scheme == "https" ? 443 : 80);
    std::string host = default_port ? url.host : url.host + ":" + std::to_string(url.port);
    conn.write_all("GET " + url.path + " HTTP/1.1\r\n"
                   "Host: " + host + "\r\n"
                   "User-Agent: tiny-browser/0.1\r\n"
                   "Accept: text/html,text/plain,text/css,*/*\r\n"
                   "Accept-Encoding: identity\r\n"
                   "Connection: close\r\n\r\n");
    std::string raw = conn.read_all();

    size_t header_end = raw.find("\r\n\r\n");
    if (header_end == std::string::npos) throw std::runtime_error("malformed HTTP response from " + url.host);

    Response r;
    std::istringstream head(raw.substr(0, header_end));
    std::string line, version;
    std::getline(head, line);
    std::istringstream(line) >> version >> r.status;
    if (r.status == 0) throw std::runtime_error("malformed HTTP status line: " + trim(line));
    while (std::getline(head, line)) {
        size_t colon = line.find(':');
        if (colon != std::string::npos) r.headers[lower(trim(line.substr(0, colon)))] = trim(line.substr(colon + 1));
    }

    r.body = raw.substr(header_end + 4);
    if (lower(r.headers["transfer-encoding"]).find("chunked") != std::string::npos) r.body = decode_chunked(r.body);
    return r;
}

}

std::string Url::str() const {
    if (scheme == "file") return "file://" + path;
    std::string s = scheme + "://" + host;
    if ((scheme == "http" && port != 80) || (scheme == "https" && port != 443)) s += ":" + std::to_string(port);
    return s + path;
}

Url parse_url(const std::string& text) {
    std::string t = trim(text);
    size_t sep = t.find("://");
    if (sep == std::string::npos) throw std::runtime_error("invalid URL: " + t);

    Url u;
    u.scheme = lower(t.substr(0, sep));
    std::string rest = t.substr(sep + 3);
    if (u.scheme == "file") {
        u.path = normalize_path(rest);
        return u;
    }
    if (u.scheme != "http" && u.scheme != "https") throw std::runtime_error("unsupported scheme: " + u.scheme);

    size_t slash = rest.find_first_of("/?#");
    std::string hostport = rest.substr(0, slash);
    std::string path = slash == std::string::npos ? "/" : rest.substr(slash);
    path = path.substr(0, path.find('#'));
    if (path.empty() || path[0] != '/') path = "/" + path;
    u.path = path;

    u.port = u.scheme == "https" ? 443 : 80;
    size_t colon = hostport.rfind(':');
    if (colon != std::string::npos) {
        try {
            u.port = std::stoi(hostport.substr(colon + 1));
        } catch (const std::exception&) {
            throw std::runtime_error("invalid port in URL: " + t);
        }
        hostport.resize(colon);
    }
    u.host = lower(hostport);
    if (u.host.empty()) throw std::runtime_error("URL has no host: " + t);
    return u;
}

Url resolve_url(const Url& base, const std::string& raw) {
    std::string href = trim(raw);
    size_t colon = href.find(':');
    size_t first_delim = href.find_first_of("/?#");
    if (colon != std::string::npos && (first_delim == std::string::npos || colon < first_delim)) return parse_url(href);
    if (href.compare(0, 2, "//") == 0) return parse_url(base.scheme + ":" + href);

    href = href.substr(0, href.find('#'));
    Url u = base;
    if (href.empty()) return u;
    std::string base_path = base.path.substr(0, base.path.find('?'));
    if (href[0] == '?') u.path = base_path + href;
    else if (href[0] == '/') u.path = normalize_path(href);
    else u.path = normalize_path(base_path.substr(0, base_path.rfind('/') + 1) + href);
    return u;
}

std::string decode_chunked(const std::string& body) {
    std::string out;
    size_t pos = 0;
    for (;;) {
        size_t eol = body.find("\r\n", pos);
        if (eol == std::string::npos) break;
        size_t size = 0;
        try {
            size = std::stoul(body.substr(pos, eol - pos), nullptr, 16);
        } catch (const std::exception&) {
            break;
        }
        if (size == 0) break;
        out.append(body, eol + 2, size);
        pos = eol + 2 + size + 2;
    }
    return out;
}

std::string to_utf8(const std::string& body, const std::string& content_type) {
    std::string probe = lower(content_type + body.substr(0, 2048));
    bool latin1 = probe.find("iso-8859-1") != std::string::npos || probe.find("windows-1252") != std::string::npos ||
                  probe.find("latin1") != std::string::npos;
    if (!latin1) return body;
    std::string out;
    for (unsigned char c : body) {
        if (c < 0x80) {
            out += static_cast<char>(c);
        } else {
            out += static_cast<char>(0xC0 | (c >> 6));
            out += static_cast<char>(0x80 | (c & 0x3F));
        }
    }
    return out;
}

Response fetch(const Url& start) {
    Url url = start;
    for (int hop = 0; hop < 6; hop++) {
        Response r = fetch_once(url);
        r.url = url;
        if (r.status >= 300 && r.status < 400 && r.headers.count("location")) {
            url = resolve_url(url, r.headers["location"]);
            continue;
        }
        return r;
    }
    throw std::runtime_error("too many redirects");
}
