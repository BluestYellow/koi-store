#include "appimage.h"
#include <QCoreApplication>
#include <QDebug>
#include <QTemporaryFile>
#include <elf.h>
#include <cstring>

using namespace Store::Image;
#define CHECK(x) do { if (!(x)) { qCritical() << __LINE__ << #x; return 1; } } while (false)

static QString embedded(QByteArray hint, bool invalid = false) {
    QTemporaryFile file;
    if (!file.open()) return {};
    Elf64_Ehdr h{};
    memcpy(h.e_ident,"\177ELF\2\1\1\0AI\2",11);
    h.e_type = ET_EXEC;
    h.e_machine = EM_X86_64;
    h.e_ehsize = sizeof(h);
    h.e_shoff = 1024;
    h.e_shnum = 3;
    h.e_shstrndx = 1;
    h.e_shentsize = sizeof(Elf64_Shdr);
    Elf64_Shdr sections[3]{};
    sections[1].sh_type = SHT_STRTAB;
    sections[1].sh_offset = 64;
    sections[1].sh_size = 11;
    sections[2].sh_name = 1;
    sections[2].sh_type = SHT_PROGBITS;
    sections[2].sh_offset = invalid ? UINT64_MAX : 128;
    sections[2].sh_size = hint.size()+1;
    QByteArray bytes(1312,0);
    memcpy(bytes.data(),&h,sizeof(h));
    memcpy(bytes.data()+64,"\0.upd_info\0",11);
    memcpy(bytes.data()+128,hint.data(),hint.size());
    memcpy(bytes.data()+1024,sections,sizeof(sections));
    memcpy(bytes.data()+1216,"hsqs",4);
    bytes[1229] = 16;
    bytes[1244] = 4;
    bytes[1256] = 96;
    if (file.write(bytes) != bytes.size() || !file.flush()) return {};
    return updateHint(file.fileName());
}

int main(int argc,char **argv) {
    QCoreApplication application(argc,argv);
    const QByteArray github = "gh-releases-zsync|localsend|localsend|latest|LocalSend-*-linux-x86-64.AppImage.zsync";
    CHECK(embedded(github) == "https://github.com/localsend/localsend/releases/latest/download/LocalSend-*-linux-x86-64.AppImage");
    CHECK(embedded(github,true).isEmpty());
    CHECK(embedded("zsync|https://downloads.example.org/app.AppImage.zsync") == "https://downloads.example.org/app.AppImage.zsync");
    CHECK(embedded("zsync|file:///tmp/test.zsync").isEmpty());
    CHECK(embedded("gh-releases-zsync|org|repo|latest|../app.AppImage.zsync").isEmpty());
    CHECK(validSource("https://github.com/example/tool"));
    CHECK(validSource("https://cdn.example.org/latest.AppImage"));
    for (const auto &s : {"http://example.org/latest.AppImage","https://127.0.0.1/a.AppImage",
                          "https://user:pass@example.org/t.AppImage","https://example.org:1234/a.AppImage",
                          "https://example.org/a.AppImage#secret","https://example.org/a.AppImage?token=test",
                          "https://github.com/user/../repo","https://example.org/dir/*"}) CHECK(!validSource(s));
    return 0;
}
