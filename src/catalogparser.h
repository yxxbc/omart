#pragma once

#include <QByteArray>
#include <QVector>

#include "catalogentry.h"

// Streaming parser for the 17 MB community catalog.
//
// QJsonDocument turns the whole file into a DOM before we can read a single
// field, which costs ~200 ms and ~100 MB of RSS. This scanner walks the bytes
// once and builds CatalogEntry objects directly, skipping the ~25 fields the
// store never shows. Returns false (with a message) on malformed JSON.
bool parseCatalogJson(const QByteArray &body, QVector<CatalogEntry> &out, QString *err = nullptr);
