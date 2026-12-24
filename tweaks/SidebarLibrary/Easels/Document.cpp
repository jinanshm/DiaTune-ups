#include "Easels.h"

#include <algorithm>

namespace SL {

EaselDocument::EaselDocument(const JsonValue& rawSnapshot) {
    JsonValue snapshot = EaselPrepareTitleSnapshot(rawSnapshot);
    m_id = snapshot.at("id").asString();
    if (m_id.empty()) m_id = NewUuid();
    m_profile = snapshot.at("profile").asString();
    if (m_profile.empty()) m_profile = "Default";
    const auto& sz = snapshot.at("size").asArray();
    if (sz.size() == 2) {
        m_width = std::clamp(sz[0].asDouble(960.0), 320.0, 16384.0);
        m_height = std::clamp(sz[1].asDouble(1200.0), 320.0, 16384.0);
    }
    m_created = snapshot.at("created").asDouble(NowUnixSeconds());
    m_modified = snapshot.at("modified").asDouble(m_created);
    m_revision = static_cast<uint64_t>(std::max<int64_t>(0, snapshot.at("revision").asInt64(0)));
    if (snapshot.at("objects").isArray()) {
        for (const auto& o : snapshot.at("objects").asArray()) {
            m_objects.push_back(EaselGrowTitle(o));
        }
    }
}

std::shared_ptr<EaselDocument> EaselDocument::CreateNew(double width, double height, const std::string& profile) {
    double w = std::clamp(width, 320.0, 16384.0);
    double h = std::clamp(height, 320.0, 16384.0);
    double now = NowUnixSeconds();
    JsonValue snap(JsonValue::Object{});
    snap.set("schema", 1);
    snap.set("titleModel", 2);
    snap.set("id", NewUuid());
    snap.set("profile", profile.empty() ? "Default" : profile);
    snap.set("revision", 0);
    snap.set("created", now);
    snap.set("modified", now);
    snap.set("size", JsonValue(JsonValue::Array{w, h}));

    JsonValue::Array objs;
    double titleW = std::max(260.0, w - 120.0);
    objs.push_back(EaselMakeTextObject(L"Untitled", EaselRect{(w - titleW) * 0.5, 64.0, titleW, 76.0}, 0, true));
    snap.set("objects", JsonValue(std::move(objs)));
    return std::make_shared<EaselDocument>(snap);
}

JsonValue EaselDocument::Snapshot() const {
    JsonValue snap(JsonValue::Object{});
    snap.set("schema", 1);
    snap.set("titleModel", 2);
    snap.set("id", m_id);
    snap.set("profile", m_profile);
    snap.set("revision", static_cast<double>(m_revision));
    snap.set("created", m_created);
    snap.set("modified", m_modified);
    snap.set("size", JsonValue(JsonValue::Array{m_width, m_height}));
    snap.set("objects", JsonValue(m_objects));
    return snap;
}

void EaselDocument::ReplaceObjects(const JsonValue::Array& newObjects, bool recordUndo) {
    if (recordUndo) {
        m_undoStack.push_back(m_objects);
        if (m_undoStack.size() > 80) m_undoStack.erase(m_undoStack.begin());
        m_redoStack.clear();
    }
    m_objects = newObjects;
    m_modified = NowUnixSeconds();
    ++m_revision;
}

void EaselDocument::Rename(const std::wstring& newTitle) {
    std::wstring clean = Trim(newTitle);
    if (clean.empty()) clean = L"Untitled";
    auto next = m_objects;
    bool updated = false;
    for (auto& o : next) {
        if (o.at("type").asString() == "text" && o.at("isTitle").asBool(false)) {
            o.set("text", WideToUtf8(clean));
            o.set("placeholder", false);
            updated = true;
            break;
        }
    }
    if (!updated) {
        double titleW = std::max(260.0, m_width - 120.0);
        auto t = EaselMakeTextObject(clean, EaselRect{(m_width - titleW) * 0.5, 64.0, titleW, 76.0}, 0, true);
        t.set("placeholder", false);
        next.insert(next.begin(), std::move(t));
    }
    ReplaceObjects(next, true);
}

bool EaselDocument::Undo() {
    if (m_undoStack.empty()) return false;
    m_redoStack.push_back(m_objects);
    m_objects = std::move(m_undoStack.back());
    m_undoStack.pop_back();
    m_modified = NowUnixSeconds();
    ++m_revision;
    return true;
}

bool EaselDocument::Redo() {
    if (m_redoStack.empty()) return false;
    m_undoStack.push_back(m_objects);
    m_objects = std::move(m_redoStack.back());
    m_redoStack.pop_back();
    m_modified = NowUnixSeconds();
    ++m_revision;
    return true;
}

} // namespace SL
