#pragma once

#include <QString>
#include <QStringList>

// One entry of the community plugin catalog (plugins.omarchy.org/catalog.json).
struct CatalogEntry {
    QString id, slug, name, description, author, version, category, kind, license, repo;
    QString installCommand, installNote, status, verification, addedDate, updatedAt, initials;
    QString thumb, detail;
    QStringList tags;
    int stars = 0;
    qint64 addedMs = 0;
    qint64 updatedMs = 0;
    bool installable = false;
    bool builtin = false;
    // Lowercased search keys, computed once at parse time.
    QString lowerName;
    QString haystack;
};
