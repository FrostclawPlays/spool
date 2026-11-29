#pragma once

#include <QString>
#include <QStringList>
#include <QVector>

// Read-only queries against the FFmpeg libraries Spool is linked with. libmpv
// normally loads the same shared libraries, so this shows what playback can use.
namespace FFmpegInfo {

struct DecoderRow {
    QString name;
    QString type;
    QString codec;
    QString description;
};

struct DemuxerRow {
    QString name;
    QString description;
    QString extensions;
};

struct OpenFormatCheck {
    QString family;
    QString label;
    bool present = false;
    QString providedBy;
};

QVector<DecoderRow> decoders();
QVector<DemuxerRow> demuxers();
QStringList protocols();

// A curated set of royalty-free and openly specified codecs and containers.
QVector<OpenFormatCheck> openFormatChecks();

// File extensions (lowercase, no dot) of every container the demuxers know,
// minus image and text formats, for building file dialog filters.
QStringList mediaExtensions();

QString versionSummary();
QString license();
QString configuration();

} // namespace FFmpegInfo
