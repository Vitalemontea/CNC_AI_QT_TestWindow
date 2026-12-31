#ifndef STREAMMARKDOWNVIEW_H
#define STREAMMARKDOWNVIEW_H

#include <QTextBrowser>
#include <QByteArray>
#include <QString>

class QTimer;
class QTextCodec;
class QTextDecoder;

// QTextBrowser that renders UTF-8 Markdown received incrementally.
// Bytes are buffered and decoded with a stateful UTF-8 decoder; a single-shot
// debounce timer coalesces high-frequency chunks into throttled renders.
// Pure text deltas are appended with a QTextCursor, while deltas containing
// Markdown structural markers (or the final finishStream call) rebuild the
// whole document from the accumulated Markdown source.
class StreamMarkdownView : public QTextBrowser
{
    Q_OBJECT

public:
    explicit StreamMarkdownView(QWidget *parent = nullptr);
    ~StreamMarkdownView();

    // Feed raw UTF-8 Markdown bytes; safe to call many times, never parses here.
    void appendBytes(const QByteArray &data);
    // Finalize the current stream: stop debounce and do a full Markdown render.
    void finishStream();
    // Interrupt the stream: stop debounce and keep the currently displayed content.
    void abortStream();
    // Debounce interval in milliseconds (default 33 ms). 0 renders on next event loop turn.
    void setDebounceInterval(int ms);
    int debounceInterval() const;
    // Maximum accumulated Markdown length in characters; 0 means unlimited.
    void setMaxAccumulatedLength(int chars);
    int maxAccumulatedLength() const;

    // Reset accumulated Markdown, decoder state and the displayed document.
    void clear();

private slots:
    void onDebounceTimeout();

private:
    bool hasStructuralMarker(const QString &delta) const;
    void renderFullMarkdown();
    void appendPlainTextDelta(const QString &delta);
    void scrollToBottomIfNeeded(bool follow);
    QString convertMarkdownToHtml(const QString &markdown) const;
    void truncateIfNeeded();
    void resetDecoder();

    QTimer *debounceTimer_;
    QTextCodec *codec_;
    QTextDecoder *decoder_;
    QString markdown_;
    QString renderedSnapshot_;
    int maxAccumulatedLength_;
    bool streamFinished_;
    bool streamFinalized_;
    bool forceFullRender_;
    bool pendingPartialTag_;
};

#endif // STREAMMARKDOWNVIEW_H
