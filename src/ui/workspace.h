#pragma once
#include "io/tables.h"
#include "io/session.h"

namespace px {
bool containsSession(std::span<const Text> paths);
bool matchesReview(const Review&, const Result&, std::string_view metric, std::string_view branch);
struct Workspace {
    Session session;
    Text base, loadedSession;
    bool dirty() const { return unsaved; }
    bool hasDocument() const { return !loadedSession.empty() || !session.cohorts.empty(); }
    void markSaved(const Text& path, Text fingerprint);
    Vector<Result> results;
    double fallbackVds = missing;
    static constexpr double defaultReferenceHz = 1000;
    double referenceHz = defaultReferenceHz;
    bool setReferenceHz(double, Text& error);
    bool setFallbackVds(double, Text& error);
    bool setLengthUm(size_t row, double, Text& error);
    bool setLotWL(size_t row, const Geometry&, Text& error);
    static bool globalWL(const Device&);
    static void markGlobalWL(Device&, bool global);
    void remove(size_t row, bool wholeDevice);
    bool seedFrom(const Workspace& original, Text& error);
    bool load(std::span<const Text> paths, Text& error, const Text& excludeDirectory = {}, Text* importOutcome = nullptr);
    void recompute();
    Device* device(size_t row);
    Cohort* cohort(size_t row);
    bool review(size_t row, const Override&, Text& error);
    bool hasReview(size_t row, std::string_view metric, std::string_view branch);
    Metric previewFit(size_t row, const Override& draft) const;
    bool applyCi(size_t row, Text& error);
    void reset(size_t row, std::string_view metric, std::string_view branch);
    bool save(const Text& path, Text& error, Text* fingerprint = nullptr) const;
    bool matchesSavedSession(const Text& path) const;
    bool bundle(const Text& directory, Text& error) const;
    bool exportTable(const Text& path, Text& error) const;

private:
    Text sessionAt(const Text& directory, Text& error) const;
    struct Input {
        Vector<Sweep> sweeps;
        Vector<size_t> missingDrain;
        Text path, error, digest;
    };
    static Input readInput(const Source&, const Text& path, Text problem = {});
    Vector<Input> inputs;
    Text savedContent; // Normalized in-memory document at the last open/save, not raw disk bytes.
    Text savedFingerprint; // The exact last read/written document, for safe in-place Save.
    bool unsaved = false;
    void checkChanges();
    void setReview(size_t row, const Override& window, bool remove);
    Analysis refit(size_t row, const Override* draft) const;
};
} // namespace px
