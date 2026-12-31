#include "streammarkdownview.h"

#include <QColor>
#include <QScrollBar>
#include <QTextCharFormat>
#include <QTextCodec>
#include <QTextCursor>
#include <QTextDocument>
#include <QTimer>

#include "md4c-html.h"

namespace {

void md4cHtmlOutput(const MD_CHAR *text, MD_SIZE size, void *userdata)
{
    if (size > 0 && text)
        static_cast<QByteArray *>(userdata)->append(text, static_cast<int>(size));
}

bool isOrderedListStart(const QString &line)
{
    if (line.isEmpty() || line.at(0).digitValue() < 0) return false;
    int i = 0;
    while (i < line.size() && line.at(i).digitValue() >= 0) ++i;
    return i > 0 && i < line.size() && line.at(i) == QLatin1Char('.');
}

bool isStructuralLine(const QString &rawLine)
{
    QString line = rawLine.trimmed();
    if (line.isEmpty()) return false;
    if (line.startsWith(QLatin1Char('#'))) return true;
    if (line.startsWith(QStringLiteral("```"))) return true;
    if (line.startsWith(QLatin1Char('-')) || line.startsWith(QLatin1Char('*')) ||
        line.startsWith(QLatin1Char('+')) || line.startsWith(QLatin1Char('>')))
        return true;
    if (isOrderedListStart(line)) return true;
    if (line.startsWith(QStringLiteral("---")) ||
        line.startsWith(QStringLiteral("***")) ||
        line.startsWith(QStringLiteral("___")))
        return true;
    if (line.contains(QStringLiteral("|---")) || line.contains(QStringLiteral("| ---")))
        return true;
    return false;
}

bool parseHexColor(const QString &value, QString *normalized)
{
    const QString v = value.trimmed();
    if (v.size() != 4 && v.size() != 7) return false;
    if (v.at(0) != QLatin1Char('#')) return false;
    for (int i = 1; i < v.size(); ++i) {
        const QChar c = v.at(i);
        const bool hex = (c >= QLatin1Char('0') && c <= QLatin1Char('9')) ||
                         (c >= QLatin1Char('a') && c <= QLatin1Char('f')) ||
                         (c >= QLatin1Char('A') && c <= QLatin1Char('F'));
        if (!hex) return false;
    }
    QString out = v.toLower();
    if (out.size() == 4) {
        out = QStringLiteral("#%1%1%2%2%3%3")
                  .arg(out.at(1)).arg(out.at(2)).arg(out.at(3));
    }
    *normalized = out;
    return true;
}

QString extractHtmlAttribute(const QString &tagBody, const QString &attrName)
{
    const QString lower = tagBody.toLower();
    const QString name = attrName.toLower();
    int pos = 0;
    while (pos < lower.size()) {
        const int idx = lower.indexOf(name, pos);
        if (idx < 0) break;
        const int after = idx + name.size();
        const bool beforeOk = idx == 0 || lower.at(idx - 1).isSpace();
        const bool afterOk = after >= lower.size() || lower.at(after).isSpace() ||
                             lower.at(after) == QLatin1Char('=');
        if (beforeOk && afterOk) {
            int eq = after;
            while (eq < lower.size() && lower.at(eq).isSpace()) ++eq;
            if (eq < lower.size() && lower.at(eq) == QLatin1Char('=')) {
                ++eq;
                while (eq < lower.size() && lower.at(eq).isSpace()) ++eq;
                if (eq >= lower.size()) return QString();
                if (lower.at(eq) == QLatin1Char('"') || lower.at(eq) == QLatin1Char('\'')) {
                    const QChar quote = lower.at(eq);
                    ++eq;
                    const int end = lower.indexOf(quote, eq);
                    if (end < 0) return QString();
                    return tagBody.mid(eq, end - eq);
                }
                int end = eq;
                while (end < lower.size() && !lower.at(end).isSpace() &&
                       lower.at(end) != QLatin1Char('/')) ++end;
                return tagBody.mid(eq, end - eq);
            }
        }
        pos = after;
    }
    return QString();
}

QString extractStyleColor(const QString &style)
{
    const QStringList decls = style.split(QLatin1Char(';'));
    for (int i = 0; i < decls.size(); ++i) {
        const QString decl = decls.at(i);
        const int colon = decl.indexOf(QLatin1Char(':'));
        if (colon <= 0) continue;
        if (decl.left(colon).trimmed().toLower() != QLatin1String("color")) continue;
        QString normalized;
        if (parseHexColor(decl.mid(colon + 1), &normalized)) return normalized;
    }
    return QString();
}

QString escapeHtmlTag(const QString &raw)
{
    return QStringLiteral("&lt;%1&gt;").arg(raw.toHtmlEscaped());
}

// Only a small allowlist of tags produced by md4c (plus inline <font>/<span>
// color tags from the model) survives. All other HTML is shown as escaped text.
QString sanitizeHtmlTag(const QString &raw)
{
    QString s = raw.trimmed();
    if (s.isEmpty() || s.startsWith(QLatin1Char('!'))) return QString();
    bool closing = false;
    if (s.startsWith(QLatin1Char('/'))) {
        closing = true;
        s = s.mid(1).trimmed();
    } else if (s.endsWith(QLatin1Char('/'))) {
        s.chop(1);
    }
    s = s.trimmed();
    int nameEnd = 0;
    while (nameEnd < s.size() && !s.at(nameEnd).isSpace()) ++nameEnd;
    const QString name = s.left(nameEnd).toLower();
    if (name.isEmpty()) return QString();

    static const char *const allowed[] = {
        "p", "br", "hr", "h1", "h2", "h3", "h4", "h5", "h6",
        "ul", "ol", "li", "blockquote", "pre", "code", "em", "strong",
        "del", "s", "a", "table", "thead", "tbody", "tr", "th", "td",
        "span", "font", "input"
    };
    bool ok = false;
    for (unsigned i = 0; i < sizeof(allowed) / sizeof(allowed[0]); ++i) {
        if (name == QLatin1String(allowed[i])) { ok = true; break; }
    }
    if (!ok) return escapeHtmlTag(raw);

    const QString attrs = s.mid(nameEnd).trimmed();
    if (name == QLatin1String("span")) {
        if (closing) return QStringLiteral("</span>");
        QString color = extractStyleColor(extractHtmlAttribute(attrs, QStringLiteral("style")));
        if (color.isEmpty()) return QString();
        return QStringLiteral("<span style=\"color:%1\">").arg(color);
    }
    if (name == QLatin1String("font")) {
        if (closing) return QStringLiteral("</font>");
        QString color;
        if (!parseHexColor(extractHtmlAttribute(attrs, QStringLiteral("color")), &color))
            return QString();
        return QStringLiteral("<font color=\"%1\">").arg(color);
    }
    if (closing) return QStringLiteral("</%1>").arg(name);
    if (attrs.isEmpty()) return QStringLiteral("<%1>").arg(name);
    return QStringLiteral("<%1 %2>").arg(name, attrs);
}

QString sanitizeRenderedHtml(const QString &html)
{
    QString out;
    out.reserve(html.size() + 64);
    int i = 0;
    while (i < html.size()) {
        const QChar ch = html.at(i);
        if (ch != QLatin1Char('<')) {
            out.append(ch);
            ++i;
            continue;
        }
        if (html.mid(i, 4) == QLatin1String("<!--")) {
            const int end = html.indexOf(QStringLiteral("-->"), i + 4);
            if (end < 0) break;
            i = end + 3;
            continue;
        }
        const int close = html.indexOf(QLatin1Char('>'), i + 1);
        if (close < 0) {
            out.append(html.mid(i).toHtmlEscaped());
            break;
        }
        out.append(sanitizeHtmlTag(html.mid(i + 1, close - i - 1)));
        i = close + 1;
    }
    return out;
}

bool isPrefixOfTagName(const QString &s, const QString &name)
{
    if (s.isEmpty()) return true;
    if (name.startsWith(s)) return true;
    if (s.startsWith(name)) {
        if (s.size() == name.size()) return true;
        const QChar c = s.at(name.size());
        return c.isSpace() || c == QLatin1Char('/');
    }
    return false;
}

// While streaming, a split tag such as "<fo" or "<font color=\"#f" may be at
// the end of the buffer. It is hidden until the next chunk completes it.
int trailingPartialColorTagStart(const QString &markdown)
{
    const int lt = markdown.lastIndexOf(QLatin1Char('<'));
    if (lt < 0) return -1;
    if (markdown.indexOf(QLatin1Char('>'), lt + 1) >= 0) return -1;
    QString tail = markdown.mid(lt + 1).toLower();
    if (tail.startsWith(QLatin1Char('!'))) return -1;
    if (tail.startsWith(QLatin1Char('/'))) tail = tail.mid(1);
    if (isPrefixOfTagName(tail, QStringLiteral("font")) ||
        isPrefixOfTagName(tail, QStringLiteral("span")))
        return lt;
    return -1;
}

bool hasOpenColorTag(const QString &markdown)
{
    const int spanOpen = markdown.count(QStringLiteral("<span"), Qt::CaseInsensitive);
    const int spanClose = markdown.count(QStringLiteral("</span"), Qt::CaseInsensitive);
    if (spanOpen > spanClose) return true;
    const int fontOpen = markdown.count(QStringLiteral("<font"), Qt::CaseInsensitive);
    const int fontClose = markdown.count(QStringLiteral("</font"), Qt::CaseInsensitive);
    return fontOpen > fontClose;
}

QString markdownDefaultStyleSheet()
{
    // Limited CSS subset supported by QTextDocument (Qt 5.3 compatible).
    return QStringLiteral(
        // Basic text colors (QTextDocument only supports a subset of CSS).
        "p { margin-top: 2px; margin-bottom: 6px; color: #1f2328; }"
        "li { margin-top: 1px; margin-bottom: 1px; color: #1f2328; }"
        "td { border: 1px solid #cccccc; padding: 3px 6px; color: #1f2328; }"
        "h1 { font-size: 15pt; font-weight: 600; margin-top: 8px; margin-bottom: 6px; color: #0b5394; }"
        "h2 { font-size: 13pt; font-weight: 600; margin-top: 8px; margin-bottom: 4px; color: #0b5394; }"
        "h3 { font-size: 11pt; font-weight: 600; margin-top: 6px; margin-bottom: 4px; color: #0b5394; }"
        "h4 { font-size: 10pt; font-weight: 600; margin-top: 4px; margin-bottom: 2px; color: #0b5394; }"
        "h5 { font-size: 10pt; font-weight: 600; margin-top: 4px; margin-bottom: 2px; color: #0b5394; }"
        "h6 { font-size: 9pt; font-weight: 600; margin-top: 4px; margin-bottom: 2px; color: #0b5394; }"
        "ul { margin-top: 2px; margin-bottom: 6px; }"
        "ol { margin-top: 2px; margin-bottom: 6px; }"
        "pre { font-family: monospace; color: #8b1a1a; background-color: #f4f4f4; margin-top: 4px; margin-bottom: 6px; padding: 4px; }"
        "code { font-family: monospace; color: #b31d28; background-color: #f0f0f0; }"
        "blockquote { color: #57606a; margin-left: 12px; }"
        "table { border-collapse: collapse; margin-top: 4px; margin-bottom: 6px; }"
        "th { border: 1px solid #cccccc; padding: 3px 6px; font-weight: 600; color: #0b5394; }"
        "a { color: #0969da; }");
}

} // namespace

StreamMarkdownView::StreamMarkdownView(QWidget *parent)
    : QTextBrowser(parent),
      debounceTimer_(new QTimer(this)),
      codec_(QTextCodec::codecForName("UTF-8")),
      decoder_(nullptr),
      maxAccumulatedLength_(200000),
      streamFinished_(true),
      streamFinalized_(true),
      forceFullRender_(false),
      pendingPartialTag_(false)
{
    setReadOnly(true);
    setOpenLinks(false);
    setOpenExternalLinks(false);
    setUndoRedoEnabled(false);
    resetDecoder();

    debounceTimer_->setSingleShot(true);
    debounceTimer_->setInterval(33);
    connect(debounceTimer_, &QTimer::timeout, this, &StreamMarkdownView::onDebounceTimeout);
    document()->setDefaultStyleSheet(markdownDefaultStyleSheet());
}

StreamMarkdownView::~StreamMarkdownView()
{
    delete decoder_;
    decoder_ = nullptr;
}

void StreamMarkdownView::resetDecoder()
{
    delete decoder_;
    decoder_ = codec_ ? codec_->makeDecoder(QTextCodec::IgnoreHeader) : nullptr;
}

void StreamMarkdownView::appendBytes(const QByteArray &data)
{
    if (data.isEmpty()) return;
    // Stateful decoder keeps incomplete multi-byte UTF-8 across chunks.
    const QString decoded = decoder_ ? decoder_->toUnicode(data)
                                     : QString::fromUtf8(data);
    if (!decoded.isEmpty()) {
        markdown_.append(decoded);
        truncateIfNeeded();
    }
    streamFinished_ = false;
    streamFinalized_ = false;
    debounceTimer_->start();
}

void StreamMarkdownView::finishStream()
{
    if (streamFinalized_) return;
    streamFinished_ = true;
    debounceTimer_->stop();
    if (!markdown_.isEmpty()) renderFullMarkdown();
    streamFinalized_ = true;
}

void StreamMarkdownView::abortStream()
{
    streamFinished_ = true;
    debounceTimer_->stop();
    // Keep whatever is currently displayed; no final full render here.
}

void StreamMarkdownView::setDebounceInterval(int ms)
{
    if (ms < 0) ms = 0;
    debounceTimer_->setInterval(ms);
}

int StreamMarkdownView::debounceInterval() const
{
    return debounceTimer_->interval();
}

void StreamMarkdownView::setMaxAccumulatedLength(int chars)
{
    if (chars < 0) chars = 0;
    maxAccumulatedLength_ = chars;
    if (maxAccumulatedLength_ > 0 && markdown_.size() > maxAccumulatedLength_) {
        truncateIfNeeded();
        if (!streamFinished_ && !streamFinalized_) debounceTimer_->start();
    }
}

int StreamMarkdownView::maxAccumulatedLength() const
{
    return maxAccumulatedLength_;
}

void StreamMarkdownView::clear()
{
    debounceTimer_->stop();
    markdown_.clear();
    renderedSnapshot_.clear();
    streamFinished_ = true;
    streamFinalized_ = true;
    forceFullRender_ = false;
    pendingPartialTag_ = false;
    resetDecoder();
    QTextBrowser::clear();
}

void StreamMarkdownView::truncateIfNeeded()
{
    if (maxAccumulatedLength_ <= 0 || markdown_.size() <= maxAccumulatedLength_)
        return;
    int cut = markdown_.size() - maxAccumulatedLength_;
    // Prefer paragraph or line boundaries so the Markdown structure at the
    // head is not cut in the middle where avoidable.
    const int para = markdown_.indexOf(QStringLiteral("\n\n"), cut);
    if (para >= 0 && para - cut <= 4096) {
        cut = para + 2;
    } else {
        const int line = markdown_.indexOf(QLatin1Char('\n'), cut);
        if (line >= 0 && line - cut <= 2048) cut = line + 1;
    }
    if (cut >= markdown_.size())
        markdown_ = markdown_.right(maxAccumulatedLength_);
    else
        markdown_.remove(0, cut);
    forceFullRender_ = true;
}

bool StreamMarkdownView::hasStructuralMarker(const QString &delta) const
{
    if (delta.isEmpty()) return false;
    const int base = markdown_.size() - delta.size();
    if (base < 0) return true;
    int lineStart = 0;
    while (lineStart < delta.size()) {
        int lineEnd = delta.indexOf(QLatin1Char('\n'), lineStart);
        if (lineEnd < 0) lineEnd = delta.size();
        const int docPos = base + lineStart;
        const bool atLineStart = (docPos == 0) ||
            markdown_.at(docPos - 1) == QLatin1Char('\n') ||
            markdown_.at(docPos - 1) == QLatin1Char('\r');
        if (atLineStart) {
            QString line = delta.mid(lineStart, lineEnd - lineStart);
            if (line.endsWith(QLatin1Char('\r'))) line.chop(1);
            if (isStructuralLine(line)) return true;
        }
        lineStart = lineEnd + 1;
    }
    return false;
}

void StreamMarkdownView::onDebounceTimeout()
{
    if (streamFinished_ || streamFinalized_) return;
    if (markdown_.isEmpty()) return;
    if (forceFullRender_ || pendingPartialTag_ || !markdown_.startsWith(renderedSnapshot_)) {
        renderFullMarkdown();
        return;
    }
    const QString delta = markdown_.mid(renderedSnapshot_.size());
    if (delta.isEmpty()) return;
    // Any color tag (or an open color span) forces a full render so the
    // streamed bytes get the same styling as the final document.
    if (hasStructuralMarker(delta) || delta.contains(QLatin1Char('<')) ||
        hasOpenColorTag(markdown_) || trailingPartialColorTagStart(markdown_) >= 0)
        renderFullMarkdown();
    else
        appendPlainTextDelta(delta);
}

void StreamMarkdownView::renderFullMarkdown()
{
    if (markdown_.isEmpty()) return;
    QScrollBar *bar = verticalScrollBar();
    const bool follow = bar->value() >= bar->maximum() - 8;
    const int oldValue = bar->value();

    QString display = markdown_;
    pendingPartialTag_ = false;
    if (!streamFinished_) {
        const int partial = trailingPartialColorTagStart(display);
        if (partial >= 0) {
            display.truncate(partial);
            pendingPartialTag_ = true;
        }
    }

    const QString html = convertMarkdownToHtml(display);
    if (!display.isEmpty()) setHtml(html);

    renderedSnapshot_ = markdown_;
    forceFullRender_ = false;
    if (!follow) bar->setValue(qMin(oldValue, bar->maximum()));
    scrollToBottomIfNeeded(follow);
}

void StreamMarkdownView::appendPlainTextDelta(const QString &delta)
{
    if (delta.isEmpty()) return;
    QScrollBar *bar = verticalScrollBar();
    const bool follow = bar->value() >= bar->maximum() - 8;

    QTextCursor cursor(document());
    cursor.movePosition(QTextCursor::End);
    QTextCharFormat format;
    format.setForeground(QColor(QStringLiteral("#1f2328")));
    cursor.beginEditBlock();
    cursor.setCharFormat(format);
    cursor.insertText(delta);
    cursor.endEditBlock();

    renderedSnapshot_ = markdown_;
    scrollToBottomIfNeeded(follow);
}

void StreamMarkdownView::scrollToBottomIfNeeded(bool follow)
{
    if (!follow) return;
    QScrollBar *bar = verticalScrollBar();
    bar->setValue(bar->maximum());
}

QString StreamMarkdownView::convertMarkdownToHtml(const QString &markdown) const
{
    const QByteArray utf8 = markdown.toUtf8();
    QByteArray html;
    html.reserve(utf8.size() + 256);
    // GFM extensions. Raw HTML is enabled so inline <font color> / <span style>
    // color tags from the model can pass through; the output is then restricted
    // to an allowlist by sanitizeRenderedHtml().
    const unsigned parserFlags = MD_DIALECT_GITHUB;
    const unsigned renderFlags = MD_HTML_FLAG_SKIP_UTF8_BOM;
    const int rc = md_html(utf8.constData(), static_cast<MD_SIZE>(utf8.size()),
                           md4cHtmlOutput, &html, parserFlags, renderFlags);
    if (rc != 0)
        return QStringLiteral("<pre>%1</pre>").arg(markdown.toHtmlEscaped());
    return sanitizeRenderedHtml(QString::fromUtf8(html));
}
