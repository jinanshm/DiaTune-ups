#include "Easels.h"

#include <cmath>
#include <set>

namespace SL {
namespace {

bool ValidNum(const JsonValue& v, double minVal, double maxVal) {
    if (!v.isNumber()) return false;
    double d = v.asDouble();
    return std::isfinite(d) && d >= minVal && d <= maxVal;
}

} // namespace

bool EaselIsValidSnapshot(const JsonValue& snapshot) {
    if (!snapshot.isObject()) return false;
    if (snapshot.at("schema").asInt64(-1) != 1) return false;
    if (!IsValidUuid(snapshot.at("id").asString())) return false;
    if (!ValidNum(snapshot.at("revision"), 0.0, 9007199254740991.0)) return false;
    if (!ValidNum(snapshot.at("created"), 0.0, 1e12)) return false;
    if (!ValidNum(snapshot.at("modified"), 0.0, 1e12)) return false;

    if (snapshot.has("profile")) {
        if (!snapshot.at("profile").isString() || !IsValidProfileName(snapshot.at("profile").asString())) return false;
    }

    const auto& size = snapshot.at("size");
    const auto& objects = snapshot.at("objects");
    if (!size.isArray() || size.asArray().size() != 2) return false;
    if (!ValidNum(size.asArray()[0], 320.0, 16384.0) || !ValidNum(size.asArray()[1], 320.0, 16384.0)) return false;
    if (!objects.isArray() || objects.asArray().size() > 10000) return false;
    if (snapshot.has("titleModel") && snapshot.at("titleModel").asInt64(-1) != 2) return false;

    static const std::set<std::string> kTypes = {
        "text", "image", "oval", "rectangle", "arrow", "pen", "heart",
        "line", "triangle", "diamond", "star", "pentagon", "hexagon"
    };
    static const std::set<std::string> kPolys = {
        "triangle", "diamond", "star", "pentagon", "hexagon"
    };

    size_t titleCount = 0;
    std::set<std::string> ids;
    for (const auto& obj : objects.asArray()) {
        if (!obj.isObject()) return false;
        std::string id = obj.at("id").asString();
        std::string type = obj.at("type").asString();
        if (!IsValidUuid(id) || ids.count(id) || !kTypes.count(type)) return false;
        if (!ValidNum(obj.at("order"), 0.0, 1e12) || !ValidNum(obj.at("z"), -1e12, 1e12)) return false;
        ids.insert(id);

        if (obj.has("isTitle") && !obj.at("isTitle").isBool()) return false;
        if (obj.at("isTitle").asBool(false) && (type != "text" || ++titleCount > 1)) return false;

        const auto& rect = obj.at("rect");
        if (!rect.isArray() || rect.asArray().size() != 4) return false;
        for (const auto& n : rect.asArray()) if (!ValidNum(n, -32768.0, 32768.0)) return false;
        if (rect.asArray()[2].asDouble() < 1.0 || rect.asArray()[3].asDouble() < 1.0) return false;

        if (type == "text") {
            if (!obj.at("text").isString() || obj.at("text").asString().size() > 1000000) return false;
            if (!ValidNum(obj.at("size"), 8.0, 240.0)) return false;
        }
        if (type == "image" && !IsValidUuid(obj.at("asset").asString())) return false;
        if (obj.has("placeholder") && !obj.at("placeholder").isBool()) return false;
        if (obj.has("bold") && !obj.at("bold").isBool()) return false;
        if (obj.has("semanticInk") && !obj.at("semanticInk").isBool()) return false;
        if (obj.has("animated") && !obj.at("animated").isBool()) return false;
        if (obj.has("font") && !obj.at("font").isString()) return false;
        if (obj.has("outline") && !obj.at("outline").isBool()) return false;
        if (obj.has("stroke") && !ValidNum(obj.at("stroke"), 1.0, 48.0)) return false;

        if (obj.has("colorAppearance")) {
            std::string app = obj.at("colorAppearance").asString();
            if (app != "light" && app != "dark") return false;
        }
        if (obj.has("crop")) {
            const auto& crop = obj.at("crop");
            if (type != "image" || !crop.isArray() || crop.asArray().size() != 4) return false;
            for (const auto& v : crop.asArray()) if (!ValidNum(v, 0.0, 1.0)) return false;
            const auto& ca = crop.asArray();
            if (ca[2].asDouble() <= 0.0 || ca[3].asDouble() <= 0.0 ||
                ca[0].asDouble() + ca[2].asDouble() > 1.000001 ||
                ca[1].asDouble() + ca[3].asDouble() > 1.000001) return false;
        }
        if (obj.has("color")) {
            const auto& col = obj.at("color");
            if (!col.isArray() || col.asArray().size() != 4) return false;
            for (const auto& c : col.asArray()) if (!ValidNum(c, 0.0, 1.0)) return false;
        }
        if (obj.has("alt") && (!obj.at("alt").isString() || obj.at("alt").asString().size() > 10000)) return false;
        if (obj.has("points")) {
            const auto& pts = obj.at("points");
            if (!pts.isArray() || pts.asArray().size() > 100000) return false;
            for (const auto& p : pts.asArray()) {
                if (!p.isArray() || p.asArray().size() != 2 ||
                    !ValidNum(p.asArray()[0], -32768.0, 32768.0) ||
                    !ValidNum(p.asArray()[1], -32768.0, 32768.0)) return false;
            }
        }
        size_t ptCount = obj.has("points") ? obj.at("points").asArray().size() : 0;
        if (type == "arrow" && ptCount != 2) return false;
        if (kPolys.count(type) && ptCount < 3) return false;
        if ((type == "pen" || type == "line") && ptCount < 2) return false;
    }
    return true;
}

} // namespace SL
