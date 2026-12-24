#include "Easels.h"

#include <algorithm>
#include <sstream>

namespace SL {

std::wstring EaselDisplayTitle(const std::wstring& title) {
    if (title.size() <= 80) return title;
    return title.substr(0, 80) + L"\x2026";
}

std::wstring EaselExtractTitle(const JsonValue::Array& objects) {
    std::vector<const JsonValue*> ordered;
    for (const auto& o : objects) ordered.push_back(&o);
    std::sort(ordered.begin(), ordered.end(), [](const JsonValue* a, const JsonValue* b) {
        return a->at("order").asDouble() < b->at("order").asDouble();
    });
    for (const JsonValue* obj : ordered) {
        if (obj->at("type").asString() != "text" || !obj->at("isTitle").asBool(false)) continue;
        std::wstring text = Utf8ToWide(obj->at("text").asString());
        std::wistringstream lines(text);
        std::wstring line;
        while (std::getline(lines, line)) {
            std::wistringstream words(line);
            std::wstring word, joined;
            while (words >> word) {
                if (!joined.empty()) joined += L" ";
                joined += word;
            }
            if (!joined.empty()) return joined;
        }
    }
    return L"Untitled";
}

JsonValue EaselMakeTextObject(const std::wstring& text, const EaselRect& frame, uint64_t order, bool placeholder) {
    JsonValue obj(JsonValue::Object{});
    obj.set("id", NewUuid());
    obj.set("type", "text");
    obj.set("order", static_cast<double>(order));
    obj.set("z", static_cast<double>(order));
    obj.set("rect", EaselRectToJson(frame));
    obj.set("text", WideToUtf8(text));
    obj.set("font", "sans");
    obj.set("size", placeholder ? 56.0 : 24.0);
    obj.set("bold", placeholder);
    obj.set("placeholder", placeholder);
    obj.set("isTitle", placeholder);
    return obj;
}

JsonValue EaselPrepareTitleSnapshot(const JsonValue& snapshot) {
    if (snapshot.at("titleModel").asInt64(-1) == 2) return snapshot;
    JsonValue prepared = snapshot;
    auto objects = snapshot.at("objects").asArray();
    std::vector<size_t> indices(objects.size());
    for (size_t i = 0; i < indices.size(); ++i) indices[i] = i;
    std::sort(indices.begin(), indices.end(), [&](size_t a, size_t b) {
        return objects[a].at("order").asDouble() < objects[b].at("order").asDouble();
    });
    for (size_t i : indices) {
        auto& o = objects[i];
        bool oldHeading = o.at("type").asString() == "text" &&
            (o.at("isTitle").asBool(false) || o.at("placeholder").asBool(false) ||
             (o.at("order").asInt64(-1) == 0 && o.at("bold").asBool(false) && o.at("size").asDouble() >= 32.0));
        if (!oldHeading) continue;
        o.set("isTitle", true);
        if (o.at("placeholder").asBool(false) && o.at("text").asString() == "Untitled Easel") {
            o.set("text", "Untitled");
        }
        break;
    }
    prepared.set("titleModel", 2);
    prepared.set("objects", JsonValue(std::move(objects)));
    return prepared;
}

JsonValue EaselGrowTitle(const JsonValue& obj) {
    if (obj.at("type").asString() != "text" || !obj.at("isTitle").asBool(false)) return obj;
    JsonValue out = obj;
    EaselRect r = EaselObjectRect(obj);
    if (r.h < 76.0) {
        r.h = 76.0;
        out.set("rect", EaselRectToJson(r));
    }
    return out;
}

} // namespace SL
