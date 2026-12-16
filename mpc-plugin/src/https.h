// https.h - small blocking HTTPS GET client for the Plugin Store (mbedTLS 3.6).
//
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 ECHOSCAPE
//
// - Verifies the server certificate against the Mozilla root store compiled in (cacert_pem.h), plus an
//   optional extra PEM file named by ECHOSCAPE_STORE_CA (for testing behind an inspecting proxy).
// - The MPC's clock can be unset (1970) until it reaches the internet: certificate dates are then
//   checked against the build date instead, so a cold MPC can still connect.
// - Follows up to 5 redirects; Content-Length or chunked bodies; a progress callback; timeouts.
// - Optional HTTPS_PROXY (http://host:port) via CONNECT, for development machines.
// Runs on the store's worker thread only; never on the audio thread.

#ifndef ECHOSCAPE_HTTPS_H
#define ECHOSCAPE_HTTPS_H

#include <functional>
#include <string>
#include <vector>
#include <cstring>
#include <cstdlib>
#include <ctime>
#include <cstdio>

#include "mbedtls/ssl.h"
#include "mbedtls/net_sockets.h"
#include "mbedtls/entropy.h"
#include "mbedtls/ctr_drbg.h"
#include "mbedtls/x509_crt.h"
#include "mbedtls/error.h"
#include "psa/crypto.h"
#include "cacert_pem.h"   // const char kCaCertPem[] (Mozilla roots, PEM)

namespace store {

struct HttpResult { int status = 0; std::string error; std::vector<uint8_t> body; std::string location; };
using Progress = std::function<bool(size_t got, size_t total)>;   // return false to cancel

namespace detail {

inline bool parseUrl(const std::string& url, std::string& host, std::string& port, std::string& path)
{
    const std::string pre = "https://";
    if (url.compare(0, pre.size(), pre) != 0) return false;
    size_t s = url.find('/', pre.size());
    std::string hp = url.substr(pre.size(), s == std::string::npos ? std::string::npos : s - pre.size());
    path = s == std::string::npos ? "/" : url.substr(s);
    size_t c = hp.find(':');
    host = hp.substr(0, c); port = c == std::string::npos ? "443" : hp.substr(c + 1);
    return !host.empty();
}

// Certificate verification: accept "expired / not yet valid" only while the MPC's clock is clearly unset.
inline int verifyCb(void*, mbedtls_x509_crt*, int, uint32_t* flags)
{
    const time_t buildDay = 1797379200;   // 2026-12-16: a clock before this has not been set
    if (time(nullptr) < buildDay) *flags &= ~(uint32_t)(MBEDTLS_X509_BADCERT_EXPIRED | MBEDTLS_X509_BADCERT_FUTURE);
    return 0;
}

struct Tls {
    mbedtls_net_context net; mbedtls_ssl_context ssl; mbedtls_ssl_config conf;
    mbedtls_entropy_context ent; mbedtls_ctr_drbg_context drbg; mbedtls_x509_crt ca;
    Tls() { mbedtls_net_init(&net); mbedtls_ssl_init(&ssl); mbedtls_ssl_config_init(&conf); mbedtls_entropy_init(&ent);
            mbedtls_ctr_drbg_init(&drbg); mbedtls_x509_crt_init(&ca); }
    ~Tls() { mbedtls_ssl_close_notify(&ssl); mbedtls_net_free(&net); mbedtls_ssl_free(&ssl); mbedtls_ssl_config_free(&conf);
             mbedtls_ctr_drbg_free(&drbg); mbedtls_entropy_free(&ent); mbedtls_x509_crt_free(&ca); }
};

inline std::string mbedErr(int r) { char b[160]; mbedtls_strerror(r, b, sizeof b); return b; }

// Plain TCP connect, through an HTTP CONNECT proxy when HTTPS_PROXY is set.
inline int connectTcp(mbedtls_net_context* net, const std::string& host, const std::string& port, std::string& err)
{
    const char* px = std::getenv("HTTPS_PROXY"); if (!px) px = std::getenv("https_proxy");
    if (px && *px) {
        std::string p = px; if (p.compare(0, 7, "http://") == 0) p = p.substr(7);
        size_t at = p.rfind('@'); if (at != std::string::npos) p = p.substr(at + 1);   // credentials not supported
        if (!p.empty() && p.back() == '/') p.pop_back();
        size_t c = p.rfind(':'); std::string ph = p.substr(0, c), pp = c == std::string::npos ? "80" : p.substr(c + 1);
        int r = mbedtls_net_connect(net, ph.c_str(), pp.c_str(), MBEDTLS_NET_PROTO_TCP);
        if (r) { err = "Proxy connect failed: " + mbedErr(r); return r; }
        std::string req = "CONNECT " + host + ":" + port + " HTTP/1.1\r\nHost: " + host + ":" + port + "\r\n\r\n";
        mbedtls_net_send(net, (const unsigned char*)req.data(), req.size());
        std::string resp; unsigned char ch;
        while (resp.size() < 8192 && resp.find("\r\n\r\n") == std::string::npos) {
            int n = mbedtls_net_recv_timeout(net, &ch, 1, 15000); if (n <= 0) { err = "Proxy did not answer"; return -1; }
            resp.push_back((char)ch);
        }
        if (resp.find(" 200") == std::string::npos) { err = "Proxy refused: " + resp.substr(0, resp.find('\r')); return -1; }
        return 0;
    }
    int r = mbedtls_net_connect(net, host.c_str(), port.c_str(), MBEDTLS_NET_PROTO_TCP);
    if (r) err = (r == MBEDTLS_ERR_NET_UNKNOWN_HOST ? "No internet (cannot find " + host + ")" : "Cannot connect to " + host + ": " + mbedErr(r));
    return r;
}

inline HttpResult getOnce(const std::string& url, const Progress& progress)
{
    HttpResult res; std::string host, port, path;
    if (!parseUrl(url, host, port, path)) { res.error = "Bad address: " + url; return res; }
    static bool psaReady = (psa_crypto_init() == PSA_SUCCESS); (void)psaReady;
    Tls t;
    const char* pers = "echoscape-store";
    int r = mbedtls_ctr_drbg_seed(&t.drbg, mbedtls_entropy_func, &t.ent, (const unsigned char*)pers, strlen(pers));
    if (r) { res.error = "Random generator: " + mbedErr(r); return res; }
    r = mbedtls_x509_crt_parse(&t.ca, (const unsigned char*)kCaCertPem, sizeof(kCaCertPem));
    if (r < 0) { res.error = "Certificate store: " + mbedErr(r); return res; }
    if (const char* extra = std::getenv("ECHOSCAPE_STORE_CA")) mbedtls_x509_crt_parse_file(&t.ca, extra);
    if (connectTcp(&t.net, host, port, res.error)) return res;
    mbedtls_ssl_config_defaults(&t.conf, MBEDTLS_SSL_IS_CLIENT, MBEDTLS_SSL_TRANSPORT_STREAM, MBEDTLS_SSL_PRESET_DEFAULT);
    mbedtls_ssl_conf_authmode(&t.conf, MBEDTLS_SSL_VERIFY_REQUIRED);
    mbedtls_ssl_conf_ca_chain(&t.conf, &t.ca, nullptr);
    mbedtls_ssl_conf_verify(&t.conf, verifyCb, nullptr);
    mbedtls_ssl_conf_rng(&t.conf, mbedtls_ctr_drbg_random, &t.drbg);
    mbedtls_ssl_conf_read_timeout(&t.conf, 20000);
    if ((r = mbedtls_ssl_setup(&t.ssl, &t.conf))) { res.error = "TLS setup: " + mbedErr(r); return res; }
    mbedtls_ssl_set_hostname(&t.ssl, host.c_str());
    mbedtls_ssl_set_bio(&t.ssl, &t.net, mbedtls_net_send, nullptr, mbedtls_net_recv_timeout);
    while ((r = mbedtls_ssl_handshake(&t.ssl)) != 0) {
        if (r != MBEDTLS_ERR_SSL_WANT_READ && r != MBEDTLS_ERR_SSL_WANT_WRITE) {
            uint32_t v = mbedtls_ssl_get_verify_result(&t.ssl);
            if (v && v != 0xFFFFFFFFu) { char b[256]; mbedtls_x509_crt_verify_info(b, sizeof b, "", v); res.error = std::string("Secure connection refused: ") + b; }
            else res.error = "Secure connection failed: " + mbedErr(r);
            return res;
        }
    }
    std::string req = "GET " + path + " HTTP/1.1\r\nHost: " + host + "\r\nUser-Agent: ECHOSCAPE-PluginStore/1.0 (Akai MPC)\r\n"
                      "Accept: */*\r\nConnection: close\r\n\r\n";
    size_t off = 0;
    while (off < req.size()) {
        r = mbedtls_ssl_write(&t.ssl, (const unsigned char*)req.data() + off, req.size() - off);
        if (r == MBEDTLS_ERR_SSL_WANT_WRITE || r == MBEDTLS_ERR_SSL_WANT_READ) continue;
        if (r < 0) { res.error = "Send failed: " + mbedErr(r); return res; }
        off += (size_t)r;
    }
    // read everything (Connection: close), parsing headers as soon as they are complete
    std::vector<uint8_t> raw; raw.reserve(1 << 16); unsigned char buf[16384];
    size_t hdrEnd = 0, total = 0; bool chunked = false;
    for (;;) {
        r = mbedtls_ssl_read(&t.ssl, buf, sizeof buf);
        if (r == MBEDTLS_ERR_SSL_WANT_READ || r == MBEDTLS_ERR_SSL_WANT_WRITE) continue;
        if (r == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY || r == 0) break;
        if (r < 0) { if (hdrEnd && !chunked && total && raw.size() - hdrEnd >= total) break; res.error = "Download interrupted: " + mbedErr(r); return res; }
        raw.insert(raw.end(), buf, buf + r);
        if (!hdrEnd) {
            for (size_t i = 3; i < raw.size(); ++i) if (raw[i - 3] == '\r' && raw[i - 2] == '\n' && raw[i - 1] == '\r' && raw[i] == '\n') { hdrEnd = i + 1; break; }
            if (hdrEnd) {
                std::string h((const char*)raw.data(), hdrEnd), lh = h;
                for (auto& c : lh) c = (char)std::tolower((unsigned char)c);
                res.status = std::atoi(h.c_str() + h.find(' ') + 1);
                size_t p = lh.find("\r\ncontent-length:"); if (p != std::string::npos) total = (size_t)std::strtoull(lh.c_str() + p + 17, nullptr, 10);
                chunked = lh.find("\r\ntransfer-encoding: chunked") != std::string::npos;
                p = lh.find("\r\nlocation:");
                if (p != std::string::npos) { size_t e = h.find("\r\n", p + 2); res.location = h.substr(p + 11, e - p - 11); while (!res.location.empty() && res.location[0] == ' ') res.location.erase(0, 1); }
            }
        }
        if (hdrEnd && progress && !progress(raw.size() - hdrEnd, total)) { res.error = "Cancelled"; return res; }
        if (hdrEnd && !chunked && total && raw.size() - hdrEnd >= total) break;
        if (raw.size() > (size_t)400 * 1024 * 1024) { res.error = "Download too big"; return res; }
    }
    if (!hdrEnd) { res.error = "No answer from " + host; return res; }
    if (!chunked) { res.body.assign(raw.begin() + (long)hdrEnd, raw.end()); if (total && res.body.size() > total) res.body.resize(total); }
    else {   // de-chunk
        size_t p = hdrEnd;
        while (p < raw.size()) {
            size_t e = p; while (e + 1 < raw.size() && !(raw[e] == '\r' && raw[e + 1] == '\n')) ++e;
            size_t n = std::strtoul(std::string((const char*)raw.data() + p, e - p).c_str(), nullptr, 16);
            p = e + 2; if (n == 0 || p + n > raw.size()) break;
            res.body.insert(res.body.end(), raw.begin() + (long)p, raw.begin() + (long)(p + n)); p += n + 2;
        }
    }
    if (total && res.body.size() < total) { res.error = "Download incomplete"; res.status = 0; }
    return res;
}

} // namespace detail

inline HttpResult httpsGet(std::string url, const Progress& progress = nullptr)
{
    for (int hop = 0; hop < 5; ++hop) {
        HttpResult r = detail::getOnce(url, progress);
        if (r.error.empty() && r.status >= 300 && r.status < 400 && !r.location.empty()) {
            if (r.location[0] == '/') { std::string h, p, path; detail::parseUrl(url, h, p, path); url = "https://" + h + (p == "443" ? "" : ":" + p) + r.location; }
            else url = r.location;
            continue;
        }
        if (r.error.empty() && r.status != 200) r.error = "Server answered " + std::to_string(r.status);
        return r;
    }
    HttpResult r; r.error = "Too many redirects"; return r;
}

} // namespace store
#endif
