#include "appimage.h"
#include "i18n.h"
#include <QBuffer>
#include <QCryptographicHash>
#include <QImageReader>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QHash>
#include <QProcess>
#include <QRegularExpression>
#include <QTemporaryFile>
#include <QtEndian>
#include <elf.h>
#include <fcntl.h>
#include <glib.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <unistd.h>

namespace Store::Image {
namespace {
constexpr qint64 maxImage = 8LL << 30;
constexpr qint64 maxRuntime = 16 << 20;

bool openRegular(QFile &file) {
    int fd = ::open(QFile::encodeName(file.fileName()),O_RDONLY|O_CLOEXEC|O_NOFOLLOW|O_NONBLOCK);
    if (fd < 0) return false;
    struct stat info{};
    if (fstat(fd,&info) == 0 && S_ISREG(info.st_mode) && info.st_size > 0 &&
        info.st_size <= maxImage && file.open(fd,QIODevice::ReadOnly,QFileDevice::AutoCloseHandle)) return true;
    close(fd);
    return false;
}

// Only the conventional ELF64 layout used by the Type 2 runtime is supported.
// Validate both possible ends before using either value as a file offset.
qint64 boundary(QFile &source) {
    Elf64_Ehdr h{};
    if (source.read(reinterpret_cast<char *>(&h),sizeof(h)) != sizeof(h) ||
        memcmp(h.e_ident,ELFMAG,SELFMAG) || h.e_ident[EI_CLASS] != ELFCLASS64 ||
        h.e_ident[EI_DATA] != ELFDATA2LSB || h.e_ident[EI_VERSION] != EV_CURRENT ||
        memcmp(h.e_ident+8,"AI\2",3) || h.e_machine != EM_X86_64 ||
        (h.e_type != ET_DYN && h.e_type != ET_EXEC) || h.e_ehsize != sizeof(h) ||
        h.e_shentsize != sizeof(Elf64_Shdr) || h.e_shnum < 2 || h.e_shoff < sizeof(h) ||
        h.e_shoff > maxRuntime) return -1;
    const auto table = h.e_shoff + h.e_shnum * sizeof(Elf64_Shdr);
    Elf64_Shdr last{};
    if (table > maxRuntime || !source.seek(table-sizeof(last)) ||
        source.read(reinterpret_cast<char *>(&last),sizeof(last)) != sizeof(last) ||
        last.sh_offset > maxRuntime || last.sh_size > maxRuntime) return -1;
    const qint64 offset = std::max<quint64>(table,last.sh_offset+last.sh_size);
    if (offset > maxRuntime || !source.seek(offset)) return -1;
    auto block = source.read(96);
    if (block.size() != 96 || !block.startsWith("hsqs")) return -1;
    auto size = qFromLittleEndian<quint32>(block.constData()+12);
    auto used = qFromLittleEndian<quint64>(block.constData()+40);
    if (qFromLittleEndian<quint32>(block.constData()+28) != 4 ||
        size < 4096 || size > 1048576 || (size & (size-1)) ||
        used < 96 || used > quint64(source.size()-offset)) return -1;
    return offset;
}

// No shell, home, session bus, host devices, network or writable host directory.
// Never fall back to running the publisher's runtime to read metadata.
QByteArray readPayload(const QString &path, qint64 offset, const QString &entry = {}, qint64 limit = 65536) {
    QProcess process;
    process.setProcessEnvironment(QProcessEnvironment{});
    process.setStandardInputFile(QProcess::nullDevice());
    process.setStandardErrorFile(QProcess::nullDevice());
    process.setChildProcessModifier([] {
        const rlimit memory{256UL<<20,256UL<<20};
        if (setrlimit(RLIMIT_AS,&memory) != 0) _exit(126);
    });
    QStringList args{"--unshare-all","--die-with-parent","--new-session","--clearenv",
        "--ro-bind","/usr/lib","/usr/lib","--ro-bind","/usr/lib64","/usr/lib64",
        "--symlink","usr/lib","/lib","--symlink","usr/lib64","/lib64",
        "--ro-bind","/usr/bin/unsquashfs","/reader","--ro-bind",path,"/image",
        "--","/reader","-processors","1","-data-queue","4","-frag-queue","4",
        "-offset",QString::number(offset),"-no-wildcards","-strict-errors"};
    if (entry.isEmpty()) args << "-lln" << "-max-depth" << "1" << "/image";
    else if (entry == "AppRun")
        args << "-lln" << "-follow-symlinks" << "-match" << "/image" << entry;
    else args << "-cat" << "/image" << entry;
    QElapsedTimer elapsed;
    elapsed.start();
    process.start("/usr/bin/bwrap",args);
    while (process.state() != QProcess::NotRunning) {
        process.waitForReadyRead(50);
        if (elapsed.elapsed() > 5000 || process.bytesAvailable() > limit) {
            process.kill();
            process.waitForFinished();
            return {};
        }
    }
    if (process.exitStatus() != QProcess::NormalExit || process.exitCode() || process.bytesAvailable() > limit)
        return {};
    return process.readAll();
}

// A followed directory may list executables below it. Check the exact link
// destination in the image, never a descendant or a path on the host.
bool linkedExecutable(const QByteArray &listing) {
    struct Node { QByteArray mode, target; };
    QHash<QByteArray,Node> nodes;
    for (const auto &line : listing.split('\n')) {
        if (line.isEmpty() || line.endsWith(" squashfs-root")) continue;
        const int start = line.indexOf(" squashfs-root/");
        if (start < 10) return false;
        auto name = line.mid(start+15);
        Node node{line.left(10),{}};
        if (line.startsWith('l')) {
            const auto arrow = name.indexOf(" -> ");
            if (arrow <= 0) return false;
            node.target = name.mid(arrow+4);
            name.truncate(arrow);
        }
        if (name.isEmpty() || nodes.contains(name)) return false;
        nodes.insert(name,node);
    }
    QByteArrayList path, pending{"AppRun"};
    int links = 0;
    while (!pending.isEmpty()) {
        const auto part = pending.takeFirst();
        if (part.isEmpty() || part == ".") continue;
        if (part == "..") {
            if (path.isEmpty()) return false;
            path.removeLast();
            continue;
        }
        path.append(part);
        const auto node = nodes.value(path.join('/'));
        if (node.mode.startsWith('l')) {
            if (++links > 16 || node.target.isEmpty() || node.target.startsWith('/') ||
                node.target.size() > 4096) return false;
            path.removeLast();
            pending = node.target.split('/') + pending;
        } else if (pending.isEmpty()) {
            return node.mode.startsWith('-') && node.mode.at(3) == 'x';
        } else if (!node.mode.startsWith('d')) return false;
    }
    return false;
}

QString desktopFile(const QString &image,qint64 offset) {
    const auto listing = readPayload(image,offset);
    bool executable = false;
    QString desktop;
    static const QRegularExpression valid("^[a-zA-Z0-9_][a-zA-Z0-9_. +()-]{0,180}\\.desktop$");
    for (auto line : listing.split('\n')) {
        if (line.isEmpty()) continue;
        int start = line.indexOf(" squashfs-root");
        if (start < 0) return {};
        auto path = line.mid(start+1);
        if (path == "squashfs-root") continue;
        if (!path.startsWith("squashfs-root/")) return {};
        auto name = path.mid(14);
        if (line.startsWith('l')) {
            const int arrow = name.indexOf(" -> ");
            if (arrow < 1) return {};
            auto target = name.mid(arrow+4);
            name.truncate(arrow);
            if (name == "AppRun" || name.endsWith(".desktop")) {
                if (target.startsWith('/') || target.split('/').contains("..")) return {};
            }
        }
        if (name == "AppRun")
            executable = line.startsWith('l') ? linkedExecutable(readPayload(image,offset,"AppRun"))
                                              : line.startsWith('-') && line.at(3) == 'x';
        if (!name.endsWith(".desktop")) continue;
        if (!desktop.isEmpty() || (!line.startsWith('-') && !line.startsWith('l'))) return {};
        desktop = QString::fromUtf8(name);
        if (!valid.match(desktop).hasMatch()) return {};
    }
    return executable ? desktop : QString();
}

// Only accept bounded PNG raster data from the image. Re-encode fresh pixels
// so desktop clients never receive embedded profiles, metadata or vector markup.
QByteArray artwork(const QString &path,qint64 offset,const QString &name) {
    QStringList entries{".DirIcon"};
    static const QRegularExpression safe(R"(\A[a-zA-Z0-9_][a-zA-Z0-9_.-]{0,150}\z)");
    if (safe.match(name).hasMatch()) entries << (name.endsWith(".png") ? name : name+".png");
    for (const auto &entry : entries) {
        auto bytes = readPayload(path,offset,entry,2*1024*1024);
        if (!bytes.startsWith("\x89PNG\r\n\x1a\n")) continue;
        QBuffer input(&bytes);
        input.open(QIODevice::ReadOnly);
        QImageReader reader(&input,"png");
        reader.setAutoDetectImageFormat(false);
        auto size = reader.size();
        if (size.isEmpty() || size.width() > 2048 || size.height() > 2048) continue;
        auto decoded = reader.read();
        if (decoded.isNull()) continue;
        auto raster = decoded.convertToFormat(QImage::Format_RGBA8888);
        QImage pixels(raster.constBits(),raster.width(),raster.height(),raster.bytesPerLine(),raster.format());
        QBuffer output;
        output.open(QIODevice::WriteOnly);
        if (pixels.scaled(256,256,Qt::KeepAspectRatio,Qt::SmoothTransformation).save(&output,"PNG"))
            return output.data();
    }
    return {};
}

QString field(GKeyFile *file, const char *key) {
    g_autofree char *value = g_key_file_get_locale_string(file,"Desktop Entry",key,"en_US",nullptr);
    const auto text = QString::fromUtf8(value).trimmed();
    if (text.size() > 160 || text.contains('\\')) return {};
    for (auto c : text) if (!c.isPrint() || c.category() == QChar::Other_Format) return {};
    return text;
}
}

QString copyDigest(const QString &path, QIODevice *copy) {
    QFile file(path);
    if (!openRegular(file)) return {};
    const qint64 size = file.size();
    QCryptographicHash digest(QCryptographicHash::Sha256);
    qint64 read = 0;
    while (read < size) {
        auto chunk = file.read(1024*1024);
        if (chunk.isEmpty() || (copy && copy->write(chunk) != chunk.size())) return {};
        read += chunk.size();
        digest.addData(chunk);
    }
    if (read != size || file.size() != size) return {};
    return QString::fromLatin1(digest.result().toHex());
}

// Only read the named ELF section inside the validated runtime. Never call
// --appimage-updateinformation on an untrusted executable.
static QString hint(QFile &file,qint64 end) {
    Elf64_Ehdr header{};
    if (end <= 0 || !file.seek(0) ||
        file.read(reinterpret_cast<char *>(&header),sizeof(header)) != sizeof(header) ||
        !header.e_shstrndx || header.e_shstrndx >= header.e_shnum || header.e_shnum > 4096 ||
        header.e_shoff > quint64(end) || header.e_shnum * sizeof(Elf64_Shdr) > end-header.e_shoff ||
        !file.seek(header.e_shoff)) return {};
    QList<Elf64_Shdr> sections(header.e_shnum);
    const auto size = qint64(sections.size()*sizeof(Elf64_Shdr));
    if (file.read(reinterpret_cast<char *>(sections.data()),size) != size) return {};
    auto contents = [&](const Elf64_Shdr &s,quint64 limit) -> QByteArray {
        if (!s.sh_size || s.sh_size > limit || s.sh_offset >= quint64(end) ||
            s.sh_size > quint64(end)-s.sh_offset || !file.seek(s.sh_offset)) return {};
        auto data = file.read(s.sh_size);
        return data.size() == qint64(s.sh_size) ? data : QByteArray();
    };
    const auto &strings = sections.at(header.e_shstrndx);
    if (strings.sh_type != SHT_STRTAB) return {};
    const auto names = contents(strings,65536);
    for (const auto &section : std::as_const(sections)) {
        if (section.sh_name >= names.size() || names.mid(section.sh_name,10) != QByteArray(".upd_info\0",10)) continue;
        const auto bytes = contents(section,8192);
        const auto parts = QString::fromUtf8(bytes.split('\0').first()).split('|');
        QString source;
        if (parts.size() == 2 && parts.first() == "zsync") source = parts[1];
        if (parts.size() == 5 && parts.first() == "gh-releases-zsync" && parts[3] == "latest" &&
            parts[4].endsWith(".AppImage.zsync",Qt::CaseInsensitive) && !parts[4].contains('/'))
            source = "https://github.com/"+parts[1]+"/"+parts[2]+"/releases/latest/download/"+parts[4].chopped(6);
        return validSource(source) ? source : QString();
    }
    return {};
}

QString zsyncDigest(const QString &path) {
    QFile file(path);
    if (!openRegular(file)) return {};
    QCryptographicHash hash(QCryptographicHash::Sha1);
    return hash.addData(&file) ? QString::fromLatin1(hash.result().toHex()) : QString();
}

QString updateHint(const QString &path) {
    QFile file(path);
    if (!openRegular(file)) return {};
    return hint(file,boundary(file));
}

Review inspect(const QString &path) {
    Review result;
    result.path = QFileInfo(path).absoluteFilePath();
    auto fail = [&](QString error) { result.error = error; return result; };
    QFile input(result.path);
    if (!openRegular(input) || boundary(input) < 0)
        return fail(Koi::tr("Choose a regular, complete Type 2 AppImage for x86-64 with a SquashFS payload."));
    QTemporaryFile copy;
    if (!copy.open()) return fail(Koi::tr("Could not create a private review copy."));
    auto &image = result.image;
    image.digest = copyDigest(result.path,&copy);
    if (image.digest.isEmpty() || !copy.flush() || !copy.seek(0))
        return fail(Koi::tr("Could not copy this AppImage. Check free space and file access."));
    const auto offset = boundary(copy);
    if (offset < 0 || !copy.seek(0)) return fail(Koi::tr("The AppImage changed during review."));
    const auto runtime = copy.read(offset);
    result.suggestion = hint(copy,offset);
    image.legacy = runtime.contains("libfuse.so.2");
    image.extract = runtime.contains("--appimage-extract-and-run");
    image.bytes = copy.size();
    const auto desktop = desktopFile(copy.fileName(),offset);
    if (desktop.isEmpty()) return fail(Koi::tr("Cannot safely inspect this AppImage. Check its contents, bubblewrap, user namespaces and squashfs-tools."));
    const auto data = readPayload(copy.fileName(),offset,desktop);
    g_autoptr(GKeyFile) file = g_key_file_new();
    if (data.isEmpty() || data.contains('\0') || !g_key_file_load_from_data(file,data.constData(),data.size(),G_KEY_FILE_NONE,nullptr) ||
        field(file,"Type") != "Application" || (image.name = field(file,"Name")).isEmpty())
        return fail(Koi::tr("The AppImage has no readable application entry."));
    image.version = field(file,"X-AppImage-Version");
    result.icon = artwork(copy.fileName(),offset,field(file,"Icon"));
    if (!result.icon.isEmpty())
        image.iconDigest = QCryptographicHash::hash(result.icon,QCryptographicHash::Sha256).toHex();
    return result;
}

Host probe() {
    Host host;
    host.library = access("/usr/lib/x86_64-linux-gnu/libfuse.so.2",R_OK) == 0;
    const int fd = open("/dev/fuse",O_RDWR|O_CLOEXEC|O_NOFOLLOW);
    if (fd >= 0) {
        struct stat info{};
        host.device = fstat(fd,&info) == 0 && S_ISCHR(info.st_mode);
        close(fd);
    }
    host.helper = access("/usr/bin/fusermount",X_OK) == 0 || access("/usr/bin/fusermount3",X_OK) == 0;
    return host;
}

Compatibility check(const Revision &image, Host host) {
    Compatibility result;
    result.missingLibrary = image.legacy && !host.library;
    QStringList issues;
    if (result.missingLibrary) issues << Koi::tr("This runtime may need the missing libfuse.so.2 library.");
    if (!host.device) issues << Koi::tr("The FUSE device is unavailable or access was denied.");
    if (!host.helper) issues << Koi::tr("The FUSE mount helper is unavailable.");
    result.normal = issues.isEmpty();
    result.warning = issues.join('\n');
    return result;
}
}
