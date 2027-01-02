#include "imageupdates.h"
#include "i18n.h"
#include <QHostAddress>
#include <QElapsedTimer>
#include <curl/curl.h>
#include <netinet/in.h>
#include <sys/socket.h>

namespace Store::Image {
bool publicAddress(const QString &address) {
    const QHostAddress ip(address);
    bool ipv4 = false;
    const auto n = ip.toIPv4Address(&ipv4);
    if (ipv4) {
        const auto a = n >> 24, b = (n >> 16) & 255;
        return a && a != 10 && a != 127 && a < 224 && !(a == 100 && b >= 64 && b <= 127) &&
            !(a == 169 && b == 254) && !(a == 172 && b >= 16 && b <= 31) &&
            !(a == 192 && (b == 168 || b == 0)) && !(a == 198 && (b == 18 || b == 19));
    }
    return ip.isInSubnet(QHostAddress("2000::"),3) && !ip.isInSubnet(QHostAddress("2002::"),16) &&
           !ip.isInSubnet(QHostAddress("2001::"),32) && !ip.isInSubnet(QHostAddress("2001:db8::"),32);
}

bool allowedRedirect(const QUrl &from,const QUrl &to) {
    if (!to.isValid() || to.scheme() != "https" || to.port() != -1 || !to.userInfo().isEmpty() ||
        to.hasFragment() || to.toEncoded().size() > 8192) return false;
    if (from.host() == to.host()) return true;
    return from.host() == "github.com" && (to.host() == "release-assets.githubusercontent.com" ||
                                           to.host() == "objects.githubusercontent.com");
}

namespace {
// Check the actual socket target, including each redirect, after DNS resolution.
curl_socket_t openSocket(void *,curlsocktype purpose,struct curl_sockaddr *address) {
    if (purpose != CURLSOCKTYPE_IPCXN || (address->family != AF_INET && address->family != AF_INET6) ||
        !publicAddress(QHostAddress(&address->addr).toString())) return CURL_SOCKET_BAD;
    return socket(address->family,address->socktype|SOCK_CLOEXEC,address->protocol);
}

struct Stream {
    const Transfer &request;
    QByteArray data;
    qint64 written = 0;
    int percent = -1;
    long status = 0;
};

size_t headers(char *data,size_t unit,size_t count,void *context) {
    auto &s = *static_cast<Stream *>(context);
    const auto length = unit*count;
    const auto line = QByteArrayView(data,length);
    if (line.startsWith("HTTP/")) s.status = line.mid(line.indexOf(' ')+1,3).toInt();
    return length;
}

size_t receive(char *data,size_t unit,size_t count,void *context) {
    auto &s = *static_cast<Stream *>(context);
    const auto n = qint64(unit*count);
    if (s.request.stop.stop_requested() || n > s.request.limit-s.written) return 0;
    s.written += n;
    if (s.status != 200) return n;
    if (!s.request.file) s.data.append(data,n);
    else if (s.request.file->write(data,n) != n) return 0;
    return n;
}

int report(void *context,curl_off_t,curl_off_t,curl_off_t,curl_off_t) {
    auto &s = *static_cast<Stream *>(context);
    if (s.request.stop.stop_requested()) return 1;
    if (s.request.file && s.request.progress && s.status == 200) {
        const int percent = int(100*s.written/s.request.limit);
        if (s.percent != percent) {
            s.percent = percent;
            s.request.progress({Koi::tr("Downloading AppImage…"),percent,{},true});
        }
    }
    return 0;
}
}

Response fetchHttps(const Transfer &request) {
    auto fail = [](const QString &error) { return Response{{},-1,{},error}; };
    static const auto initialized = curl_global_init(CURL_GLOBAL_DEFAULT);
    auto url = request.url;
    if (initialized != CURLE_OK || !allowedRedirect(url,url) || request.limit <= 0)
        return fail(Koi::tr("Invalid HTTPS update request."));
    QElapsedTimer elapsed;
    elapsed.start();
    for (int hop = 0; hop < 5; ++hop) {
        const auto remaining = (request.file ? 900000L : 15000L)-elapsed.elapsed();
        if (request.stop.stop_requested() || remaining <= 0) break;
        std::unique_ptr<CURL,decltype(&curl_easy_cleanup)> handle(curl_easy_init(),curl_easy_cleanup);
        auto curl = handle.get();
        if (!curl) break;
        Stream stream{request,{}};
        const auto encoded = url.toEncoded();
        curl_easy_setopt(curl,CURLOPT_URL,encoded.constData());
        curl_easy_setopt(curl,CURLOPT_PROTOCOLS_STR,"https");
        curl_easy_setopt(curl,CURLOPT_PROXY,"");
        curl_easy_setopt(curl,CURLOPT_OPENSOCKETFUNCTION,openSocket);
        curl_easy_setopt(curl,CURLOPT_USERAGENT,"Koi-Store/AppImage");
        curl_easy_setopt(curl,CURLOPT_NOSIGNAL,1L);
        curl_easy_setopt(curl,CURLOPT_CONNECTTIMEOUT_MS,8000L);
        curl_easy_setopt(curl,CURLOPT_TIMEOUT_MS,long(remaining));
        curl_easy_setopt(curl,CURLOPT_LOW_SPEED_LIMIT,128L);
        curl_easy_setopt(curl,CURLOPT_LOW_SPEED_TIME,30L);
        curl_easy_setopt(curl,CURLOPT_NOBODY,request.head ? 1L : 0L);
        curl_easy_setopt(curl,CURLOPT_MAXFILESIZE_LARGE,curl_off_t(request.limit));
        curl_easy_setopt(curl,CURLOPT_HEADERFUNCTION,headers);
        curl_easy_setopt(curl,CURLOPT_HEADERDATA,&stream);
        curl_easy_setopt(curl,CURLOPT_WRITEFUNCTION,receive);
        curl_easy_setopt(curl,CURLOPT_WRITEDATA,&stream);
        curl_easy_setopt(curl,CURLOPT_XFERINFOFUNCTION,report);
        curl_easy_setopt(curl,CURLOPT_XFERINFODATA,&stream);
        curl_easy_setopt(curl,CURLOPT_NOPROGRESS,0L);
        auto status = curl_easy_perform(curl);
        if (status != CURLE_OK) return fail(QString::fromLatin1(curl_easy_strerror(status)));
        long code = 0;
        curl_easy_getinfo(curl,CURLINFO_RESPONSE_CODE,&code);
        if (code >= 300 && code < 400) {
            char *location = nullptr;
            curl_easy_getinfo(curl,CURLINFO_REDIRECT_URL,&location);
            auto next = QUrl::fromEncoded(QByteArray(location),QUrl::StrictMode);
            if (!location || !allowedRedirect(url,next)) return fail(Koi::tr("The update redirect is not allowed."));
            url = next;
            continue;
        }
        if (code != 200) return fail(Koi::tr("Update server returned HTTP %1.").arg(code));
        curl_off_t size = -1;
        curl_easy_getinfo(curl,CURLINFO_CONTENT_LENGTH_DOWNLOAD_T,&size);
        struct curl_header *etag = nullptr;
        QString tag;
        if (curl_easy_header(curl,"ETag",0,CURLH_HEADER,-1,&etag) == CURLHE_OK)
            tag = QString::fromLatin1(etag->value);
        return {std::move(stream.data),size,tag};
    }
    return fail(Koi::tr("The update request timed out or redirected too many times."));
}
}
