#include "store.h"
#include "packagepolicy.h"
#include <QRegularExpression>
#include <array>

namespace Store {
namespace {
QString fold(const QString &text) {
    auto result = text.toCaseFolded().normalized(QString::NormalizationForm_D);
    result.removeIf([](QChar c) { return c.category() == QChar::Mark_NonSpacing; });
    return result;
}

// Each row is a concept. Match whole metadata tokens so "art" and "cart"
// do not become synonyms. Keep provider IDs intact for literal searches.
const QHash<QString,quint64> &vocabulary() {
    static const auto words = [] {
        constexpr const char *groups[] = {
            "browser browsers webbrowser browsing surf navegador navegadores navegar",
            "internet web online",
            "photo photos photograph photographs photography picture pictures foto fotos fotografia fotografias",
            "image images imagem imagens",
            "edit edits editing editor editors manipulation retouch editar edicao",
            "draw drawing paint painting illustration sketch desenhar desenho pintar pintura",
            "video videos movie movies film films filme filmes",
            "music audio songs song musica musicas som",
            "play player playback listen watch ouvir tocar assistir reprodutor reproduzir",
            "record recorder recording gravar gravacao gravador",
            "screen tela",
            "screenshot screenshots screengrab captura capturar",
            "screencast screencasting screenrecorder",
            "chat messaging messenger instantmessaging mensagens conversa conversar",
            "email mail e-mail correio",
            "send enviar mandar",
            "pdf pdfs",
            "calendar agenda scheduling calendario",
            "task tasks todo tarefas tarefa",
            "note notes notetaking notebook notas anotacoes anotar",
            "password passwords credentials senha senhas",
            "manager management manage gerenciar gerenciador",
            "files file filemanager arquivos arquivo",
            "archive archiver compression compress zip compactar descompactar",
            "text texto textos",
            "code coding programming development ide codigo programacao programar",
            "terminal terminalemulator console shell",
            "game games gaming jogo jogos jogar",
            "calculator calculate calculadora calcular",
            "spreadsheet spreadsheets planilha planilhas",
            "wordprocessor documents document documento documentos",
            "read reader viewer viewing ler leitor visualizar visualizador",
            "convert converter conversion conversor conversao",
            "download downloader downloads baixar",
            "translate translator translation traduzir tradutor traducao",
            "backup backups restore restaurar",
            "torrent torrents bittorrent",
            "map maps navigation mapa mapas navegacao",
            "camera webcam cameras",
            "education learning learn estudar aprender educacao"
        };
        static_assert(std::size(groups) <= 64);
        QHash<QString,quint64> result;
        for (size_t i = 0; i < std::size(groups); ++i)
            for (const auto &word : QString::fromLatin1(groups[i]).split(' '))
                result[word] |= quint64(1) << i;
        return result;
    }();
    return words;
}

quint64 conceptsFor(const QString &text) {
    static const QRegularExpression separator("[^a-z0-9]+");
    const auto &words = vocabulary();
    quint64 concepts = 0;
    for (const auto &token : text.split(separator,Qt::SkipEmptyParts)) {
        concepts |= words.value(token);
        if (token == "webbrowser") concepts |= words.value("web");
        if (token == "filemanager") concepts |= words.value("manager");
        if (token == "texteditor") concepts |= words.value("text") | words.value("edit");
        if (token == "audiovideoediting") concepts |= words.value("edit");
    }
    if (concepts & words.value("screencast")) concepts |= words.value("screen");
    if (concepts & words.value("screenshot")) concepts |= words.value("screen");
    return concepts;
}

struct Document {
    QString id, name, summary, metadata, categories;
    quint64 primary = 0, related = 0, purpose = 0;

    explicit Document(const App &app)
        : id(fold(app.id)), name(app.name == app.id ? id : fold(app.name)), summary(fold(app.summary)) {
        if (!app.graphical) return;
        const auto categories = app.listing ? app.listing->categories : QStringList{};
        const auto tags = fold(categories.join(' '));
        this->categories = " " + tags + " ";
        const auto keywords = app.listing ? fold(app.listing->keywords) : QString();
        metadata = fold(app.componentId()) + " " + keywords;
        primary = conceptsFor(name + " " + summary + " " + tags);
        related = conceptsFor(keywords);
        const auto &words = vocabulary();
        const auto description = name + " " + summary;
        if (description.contains("text editor") || categories.contains("TextEditor"))
            purpose |= words.value("edit") | words.value("text");
        if (!description.contains("metadata") &&
            (description.contains("video edit") || description.contains("edit video")))
            purpose |= words.value("edit") | words.value("video");
        if ((primary & words.value("read")) && ((primary | related) & words.value("pdf") || id.contains("pdf")))
            purpose |= words.value("read") | words.value("pdf");
        if ((categories.contains("Email") && !description.contains("viewer")) || description.contains("email client") ||
            description.contains("mail client") || description.contains("e-mail client"))
            purpose |= words.value("email") | words.value("send");
        if (description.contains("web browser") && !description.contains("mobile") &&
            !description.contains("browser for ") && !description.contains("embedded"))
            purpose |= words.value("browser") | words.value("web");
        if ((primary | related) & words.value("screencast")) related |= words.value("record");
        // Avoid treating firmware and disk images as photographs.
        if (categories.isEmpty() || categories.contains("Graphics") || categories.contains("Photography")) {
            if ((primary | related) & words.value("image")) related |= words.value("photo");
            if ((primary | related) & words.value("photo")) related |= words.value("image");
        }
        // File and database browsers can also have "browser" in their name.
        if (!(primary & words.value("web")) && !categories.isEmpty())
            primary &= ~words.value("browser");
    }
};

struct Term {
    QString word;
    quint64 concepts;
};

QList<Term> terms(const QString &query) {
    static const QSet<QString> connectors{"a","an","the","for","to","of","and","de","da","do","para","e","um","uma","app","apps","aplicativo","aplicativos"};
    const auto parts = query.split(' ');
    QList<Term> result;
    const auto &words = vocabulary();
    for (int i = 0; i < parts.size(); ++i) {
        const auto &part = parts.at(i);
        if (parts.size() > 1 && connectors.contains(part)) continue;
        quint64 concepts = words.value(part);
        if (!concepts && i == parts.size()-1 && part.size() >= 3) {
            for (auto it = words.cbegin(); it != words.cend(); ++it)
                if (it.key().startsWith(part)) concepts |= it.value();
        }
        result.append({part,concepts});
    }
    if (result.isEmpty()) result.append({query,0});
    return result;
}

enum Relevance { Exact, Prefix, Purpose, Name, Metadata, Summary, Concept, Related, NoMatch };

Relevance relevance(const Document &doc, const QString &query, const QList<Term> &terms) {
    if (doc.id == query || doc.name == query) return Exact;
    if (doc.name.startsWith(query) || doc.id.startsWith(query)) return Prefix;
    if (doc.purpose && std::all_of(terms.begin(),terms.end(),[&](const auto &term) {
        return (term.concepts & doc.purpose) != 0;
    })) return Purpose;
    Relevance score = Name;
    for (const auto &term : terms) {
        if (doc.name.contains(term.word) || doc.id.contains(term.word)) continue;
        if (doc.metadata.contains(term.word) || (!doc.categories.isEmpty() && doc.categories.contains(" " + term.word + " "))) score = std::max(score,Metadata);
        else if (doc.summary.contains(term.word)) score = std::max(score,Summary);
        else if (term.concepts & doc.primary) score = std::max(score,Concept);
        else if (term.concepts & doc.related) score = Related;
        else return NoMatch;
    }
    return score;
}
}

struct SearchIndex {
    QList<Document> documents;
};

void Catalog::indexSearch() {
    auto index = std::make_shared<SearchIndex>();
    index->documents.reserve(apps.size());
    for (const auto &app : apps) index->documents.emplaceBack(app);
    searchIndex = std::move(index);
}

QList<int> Catalog::discoverMatches(const QString &query) const {
    const auto normalized = fold(query);
    if (normalized.isEmpty()) return {};
    const auto tokens = terms(normalized);
    const bool indexed = searchIndex && indexedSize == apps.size();
    // Preserve catalog order for ties without sorting thousands of one-letter matches.
    std::array<QList<int>,NoMatch> buckets;
    for (int i = 0; i < apps.size(); ++i) {
        const auto &app = apps.at(i);
        if (app.isRuntime || app.lastKnownOnly) continue;
        const auto score = indexed ? relevance(searchIndex->documents.at(i),normalized,tokens)
                                   : relevance(Document(app),normalized,tokens);
        if (score != NoMatch) buckets[score].append(i);
    }
    QList<int> results;
    for (auto &bucket : buckets) {
        // Prefer desktop integration only among equally relevant applications.
        if (bucket.size() > 1) std::stable_partition(bucket.begin(),bucket.end(),[&](int i) {
            const auto &app = apps.at(i);
            return app.graphical && app.source == Source::Apt && Policy::desktopPackage(app.id);
        });
        results += std::move(bucket);
    }
    return results;
}
}
