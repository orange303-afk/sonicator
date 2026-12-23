#pragma once

namespace sonicator {
class Database;

// Both connections hold BEGIN IMMEDIATE for the duration of a move.
// Throws if the new catalog is incomplete, damaged or differs from the live snapshot.
void verifyCatalogCopy(Database& source, Database& copy);
} // namespace sonicator
