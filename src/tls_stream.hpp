#pragma once
#include <openssl/ssl.h>
#include <openssl/err.h>
#include <openssl/x509v3.h>
#include <cstdlib>
#include <memory>
#include <stdexcept>
#include <string>
#ifdef _WIN32
#include <wincrypt.h>
#endif

namespace relay {
// The same validation and nonblocking transport for WSS, direct TLS
// Telnet and raw TLS. This never falls back to an unencrypted stream.
class TlsStream {
    std::unique_ptr<SSL_CTX, decltype(&SSL_CTX_free)> ctx{SSL_CTX_new(TLS_client_method()), SSL_CTX_free};
    std::unique_ptr<SSL, decltype(&SSL_free)> session{nullptr, SSL_free};
    static void require(bool ok) {
        if (!ok)
            throw std::runtime_error("TLS setup failed. Check the host and certificate trust settings.");
    }

  public:
    TlsStream(int fd, const std::string &host) {
        require(ctx && SSL_CTX_set_min_proto_version(ctx.get(), TLS1_2_VERSION));
        SSL_CTX_set_verify(ctx.get(), SSL_VERIFY_PEER, nullptr);
#if defined(RELAY_CONNECTIONS_TEST)
        // Dedicated loopback test binary only. Its roots are disposable.
        auto path = std::getenv("SSL_CERT_FILE");
        require(path && SSL_CTX_load_verify_locations(ctx.get(), path, nullptr) == 1);
#elif defined(_WIN32)
        auto roots = CertOpenSystemStoreW(0, L"ROOT");
        require(roots != nullptr);
        PCCERT_CONTEXT cert = nullptr;
        while ((cert = CertEnumCertificatesInStore(roots, cert))) {
            const unsigned char *p = cert->pbCertEncoded;
            if (auto x = d2i_X509(nullptr, &p, cert->cbCertEncoded)) {
                X509_STORE_add_cert(SSL_CTX_get_cert_store(ctx.get()), x);
                X509_free(x);
            }
        }
        CertCloseStore(roots, 0);
#else
        require(SSL_CTX_set_default_verify_paths(ctx.get()) == 1);
#endif
        session.reset(SSL_new(ctx.get()));
        require(get() && SSL_set_fd(get(), fd) == 1);
        auto param = SSL_get0_param(get());
        X509_VERIFY_PARAM_set_hostflags(param, X509_CHECK_FLAG_NO_PARTIAL_WILDCARDS);
        // An IPv6 interface index is local routing metadata.
        if (host.find(':') != host.npos) {
            require(X509_VERIFY_PARAM_set1_ip_asc(param, host.substr(0, host.find('%')).c_str()) == 1);
        } else if (X509_VERIFY_PARAM_set1_ip_asc(param, host.c_str()) != 1) {
            require(X509_VERIFY_PARAM_set1_host(param, host.c_str(), host.size()) == 1 &&
                    SSL_set_tlsext_host_name(get(), host.c_str()) == 1);
        }
    }
    SSL *get() const { return session.get(); }
    // Returns true when the socket needs to be writable to make progress.
    bool retry(int rc) const {
        const int error = SSL_get_error(get(), rc);
        if (error == SSL_ERROR_WANT_READ || error == SSL_ERROR_WANT_WRITE)
            return error == SSL_ERROR_WANT_WRITE;
        if (SSL_get_verify_result(get()) != X509_V_OK)
            throw std::runtime_error(
                "TLS certificate verification failed. Check the board address, validity and trust chain.");
        if (error == SSL_ERROR_ZERO_RETURN)
            throw std::runtime_error("The board closed the TLS connection.");
        throw std::runtime_error("TLS connection failed. Check the protocol and port.");
    }
};
} // namespace relay
