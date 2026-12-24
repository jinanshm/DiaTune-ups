#include "Easels.h"

#include <objidl.h>
#include <gdiplus.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <set>

namespace SL {
namespace {

void EnsureGdiPlus() {
    static ULONG_PTR s_token = 0;
    if (!s_token) {
        Gdiplus::GdiplusStartupInput input;
        Gdiplus::GdiplusStartup(&s_token, &input, nullptr);
    }
}

Gdiplus::Color ToGpColor(const std::array<double, 4>& rgba) {
    auto ch = [](double v) -> BYTE {
        int i = static_cast<int>(v * 255.0 + 0.5);
        return static_cast<BYTE>(std::clamp(i, 0, 255));
    };
    return Gdiplus::Color(ch(rgba[3]), ch(rgba[0]), ch(rgba[1]), ch(rgba[2]));
}

void BuildSmoothPath(Gdiplus::GraphicsPath& path, const std::vector<EaselPoint>& pts) {
    if (pts.empty()) return;
    if (pts.size() == 1) {
        path.AddEllipse(static_cast<float>(pts[0].x - 1), static_cast<float>(pts[0].y - 1), 2.0f, 2.0f);
        return;
    }
    EaselPoint cur = pts[0];
    for (size_t i = 1; i < pts.size(); ++i) {
        EaselPoint ctrl = pts[i - 1];
        EaselPoint next = pts[i];
        EaselPoint end = (i == pts.size() - 1) ? next : EaselPoint{(ctrl.x + next.x) * 0.5, (ctrl.y + next.y) * 0.5};
        Gdiplus::PointF p0(static_cast<float>(cur.x), static_cast<float>(cur.y));
        Gdiplus::PointF p1(static_cast<float>(cur.x + (ctrl.x - cur.x) * 2.0 / 3.0),
                           static_cast<float>(cur.y + (ctrl.y - cur.y) * 2.0 / 3.0));
        Gdiplus::PointF p2(static_cast<float>(end.x + (ctrl.x - end.x) * 2.0 / 3.0),
                           static_cast<float>(end.y + (ctrl.y - end.y) * 2.0 / 3.0));
        Gdiplus::PointF p3(static_cast<float>(end.x), static_cast<float>(end.y));
        path.AddBezier(p0, p1, p2, p3);
        cur = end;
    }
}

void AddRoundedRect(Gdiplus::GraphicsPath& path, float x, float y, float w, float h, float r) {
    float d = std::min({r * 2.0f, w, h});
    if (d <= 0.1f) {
        path.AddRectangle(Gdiplus::RectF(x, y, w, h));
        return;
    }
    path.AddArc(x, y, d, d, 180.0f, 90.0f);
    path.AddArc(x + w - d, y, d, d, 270.0f, 90.0f);
    path.AddArc(x + w - d, y + h - d, d, d, 0.0f, 90.0f);
    path.AddArc(x, y + h - d, d, d, 90.0f, 90.0f);
    path.CloseFigure();
}

void DrawArrow(Gdiplus::Graphics& g, EaselPoint s, EaselPoint e, float stroke, Gdiplus::Color col) {
    Gdiplus::Pen pen(col, stroke);
    pen.SetStartCap(Gdiplus::LineCapRound);
    pen.SetEndCap(Gdiplus::LineCapRound);
    pen.SetLineJoin(Gdiplus::LineJoinRound);
    g.DrawLine(&pen, static_cast<float>(s.x), static_cast<float>(s.y),
               static_cast<float>(e.x), static_cast<float>(e.y));
    double len = std::hypot(e.x - s.x, e.y - s.y);
    if (len < 1.0) return;
    double angle = std::atan2(e.y - s.y, e.x - s.x);
    double head = std::min(len * 0.4, std::max(12.0, stroke * 4.0));
    constexpr double kPi = 3.14159265358979323846;
    for (int side : {-1, 1}) {
        double ray = angle + side * (kPi / 6.0);
        g.DrawLine(&pen, static_cast<float>(e.x), static_cast<float>(e.y),
                   static_cast<float>(e.x - head * std::cos(ray)),
                   static_cast<float>(e.y - head * std::sin(ray)));
    }
}

void DrawSelectionHandles(Gdiplus::Graphics& g, const JsonValue& obj, const EaselRect& r,
                          Gdiplus::Color accent, Gdiplus::Color bg) {
    std::string type = obj.at("type").asString();
    Gdiplus::Pen borderPen(accent, 1.25f);
    Gdiplus::SolidBrush fillBrush(accent);
    Gdiplus::Pen ringPen(bg, 1.25f);

    std::vector<EaselPoint> handles;
    if (type == "arrow" && obj.at("points").asArray().size() >= 2) {
        auto pts = EaselJsonToPoints(obj.at("points"));
        handles.push_back(pts.front());
        handles.push_back(pts.back());
    } else {
        g.DrawRectangle(&borderPen, static_cast<float>(r.x - 4), static_cast<float>(r.y - 4),
                        static_cast<float>(r.w + 8), static_cast<float>(r.h + 8));
        handles = {
            {r.x - 4, r.y - 4}, {r.midX(), r.y - 4}, {r.maxX() + 4, r.y - 4},
            {r.x - 4, r.midY()},                     {r.maxX() + 4, r.midY()},
            {r.x - 4, r.maxY() + 4}, {r.midX(), r.maxY() + 4}, {r.maxX() + 4, r.maxY() + 4}
        };
    }
    for (const auto& p : handles) {
        float hx = static_cast<float>(p.x - 4.0);
        float hy = static_cast<float>(p.y - 4.0);
        g.FillRectangle(&fillBrush, hx, hy, 8.0f, 8.0f);
        g.DrawRectangle(&ringPen, hx, hy, 8.0f, 8.0f);
    }
}

} // namespace

bool RenderEaselToBgra(const std::shared_ptr<EaselDocument>& doc,
                       const JsonValue::Array& objects,
                       const std::vector<std::string>& selectedIds,
                       const std::vector<EaselSnapGuide>& guides,
                       bool hasMarquee, const EaselRect& marquee,
                       bool darkTheme,
                       const std::array<uint8_t, 4>& accentBgra,
                       const std::string& editingTextId,
                       double scale,
                       int& outW, int& outH, std::vector<uint8_t>& outBgra) {
    if (!doc) return false;
    EnsureGdiPlus();
    double safeScale = std::clamp(scale, 0.25, 3.0);
    outW = std::max(1, static_cast<int>(std::ceil(doc->canvasWidth() * safeScale)));
    outH = std::max(1, static_cast<int>(std::ceil(doc->canvasHeight() * safeScale)));
    outBgra.assign(static_cast<size_t>(outW) * static_cast<size_t>(outH) * 4, 0);

    Gdiplus::Bitmap bmp(outW, outH, outW * 4, PixelFormat32bppPARGB, outBgra.data());
    Gdiplus::Graphics g(&bmp);
    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    g.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAliasGridFit);
    g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
    g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHighQuality);

    Gdiplus::Color bgColor = darkTheme ? Gdiplus::Color(255, 28, 28, 32) : Gdiplus::Color(255, 255, 255, 255);
    g.Clear(bgColor);
    g.ScaleTransform(static_cast<float>(safeScale), static_cast<float>(safeScale));

    std::vector<const JsonValue*> sorted;
    sorted.reserve(objects.size());
    for (const auto& o : objects) sorted.push_back(&o);
    std::stable_sort(sorted.begin(), sorted.end(), [](const JsonValue* a, const JsonValue* b) {
        return a->at("z").asDouble(0.0) < b->at("z").asDouble(0.0);
    });

    std::set<std::string> selSet(selectedIds.begin(), selectedIds.end());
    Gdiplus::Color accentCol(255, accentBgra[2], accentBgra[1], accentBgra[0]);

    for (const JsonValue* obj : sorted) {
        std::string id = obj->at("id").asString();
        std::string type = obj->at("type").asString();
        EaselRect r = EaselObjectRect(*obj);
        if (r.w <= 0 || r.h <= 0) continue;

        if (type == "text") {
            if (id != editingTextId) {
                std::wstring text = Utf8ToWide(obj->at("text").asString());
                float fontSize = static_cast<float>(std::clamp(obj->at("size").asDouble(24.0), 8.0, 240.0));
                int style = obj->at("bold").asBool(false) ? Gdiplus::FontStyleBold : Gdiplus::FontStyleRegular;
                Gdiplus::FontFamily fam(L"Segoe UI");
                Gdiplus::Font font(&fam, fontSize, style, Gdiplus::UnitPixel);
                auto col = ToGpColor(EaselResolveObjectColor(*obj, darkTheme));
                if (obj->at("placeholder").asBool(false) && text == L"Untitled") {
                    col = Gdiplus::Color(115, col.GetR(), col.GetG(), col.GetB());
                }
                Gdiplus::SolidBrush brush(col);
                Gdiplus::StringFormat fmt;
                fmt.SetAlignment(obj->at("isTitle").asBool(false) ? Gdiplus::StringAlignmentCenter : Gdiplus::StringAlignmentNear);
                fmt.SetLineAlignment(Gdiplus::StringAlignmentNear);
                Gdiplus::RectF layout(static_cast<float>(r.x + 4), static_cast<float>(r.y + 4),
                                      static_cast<float>(std::max(1.0, r.w - 8)),
                                      static_cast<float>(std::max(1.0, r.h - 8)));
                g.DrawString(text.c_str(), static_cast<int>(text.size()), &font, layout, &fmt, &brush);
            }
        } else if (type == "image") {
            std::wstring assetPath = EaselStore::Shared().FindAssetPath(doc->id(), obj->at("asset").asString());
            Gdiplus::GraphicsState st = g.Save();
            Gdiplus::GraphicsPath clip;
            AddRoundedRect(clip, static_cast<float>(r.x), static_cast<float>(r.y),
                           static_cast<float>(r.w), static_cast<float>(r.h), 2.0f);
            g.SetClip(&clip);
            if (!assetPath.empty()) {
                Gdiplus::Image img(assetPath.c_str());
                if (img.GetLastStatus() == Gdiplus::Ok) {
                    float sx = 0, sy = 0, sw = static_cast<float>(img.GetWidth()), sh = static_cast<float>(img.GetHeight());
                    if (obj->has("crop") && obj->at("crop").asArray().size() == 4) {
                        const auto& c = obj->at("crop").asArray();
                        sx = static_cast<float>(c[0].asDouble() * img.GetWidth());
                        sy = static_cast<float>(c[1].asDouble() * img.GetHeight());
                        sw = static_cast<float>(std::max(1.0, c[2].asDouble() * img.GetWidth()));
                        sh = static_cast<float>(std::max(1.0, c[3].asDouble() * img.GetHeight()));
                    }
                    g.DrawImage(&img,
                                Gdiplus::RectF(static_cast<float>(r.x), static_cast<float>(r.y),
                                               static_cast<float>(r.w), static_cast<float>(r.h)),
                                sx, sy, sw, sh, Gdiplus::UnitPixel);
                }
            } else {
                Gdiplus::SolidBrush ph(darkTheme ? Gdiplus::Color(25, 255, 255, 255) : Gdiplus::Color(15, 0, 0, 0));
                g.FillRectangle(&ph, static_cast<float>(r.x), static_cast<float>(r.y),
                                static_cast<float>(r.w), static_cast<float>(r.h));
                Gdiplus::FontFamily fam(L"Segoe UI");
                Gdiplus::Font font(&fam, 13.0f, Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
                Gdiplus::SolidBrush tb(darkTheme ? Gdiplus::Color(150, 255, 255, 255) : Gdiplus::Color(150, 0, 0, 0));
                g.DrawString(L"Image unavailable", -1, &font,
                             Gdiplus::PointF(static_cast<float>(r.x + 12), static_cast<float>(r.y + 12)), &tb);
            }
            g.Restore(st);
        } else {
            Gdiplus::Color col = ToGpColor(EaselResolveObjectColor(*obj, darkTheme));
            float stroke = static_cast<float>(obj->at("stroke").asDouble(3.0));
            bool outline = obj->at("outline").asBool(false);
            Gdiplus::Pen pen(col, stroke);
            pen.SetStartCap(Gdiplus::LineCapRound);
            pen.SetEndCap(Gdiplus::LineCapRound);
            pen.SetLineJoin(Gdiplus::LineJoinRound);
            Gdiplus::SolidBrush brush(col);

            if (type == "rectangle") {
                Gdiplus::GraphicsPath p;
                AddRoundedRect(p, static_cast<float>(r.x), static_cast<float>(r.y),
                               static_cast<float>(r.w), static_cast<float>(r.h), 2.0f);
                if (outline) g.DrawPath(&pen, &p); else g.FillPath(&brush, &p);
            } else if (type == "oval") {
                if (outline) g.DrawEllipse(&pen, static_cast<float>(r.x), static_cast<float>(r.y),
                                           static_cast<float>(r.w), static_cast<float>(r.h));
                else g.FillEllipse(&brush, static_cast<float>(r.x), static_cast<float>(r.y),
                                   static_cast<float>(r.w), static_cast<float>(r.h));
            } else if (type == "heart") {
                auto pts = obj->has("points") ? EaselJsonToPoints(obj->at("points")) : EaselShapeTemplate("heart", r);
                Gdiplus::GraphicsPath p;
                BuildSmoothPath(p, pts);
                p.CloseFigure();
                if (outline) g.DrawPath(&pen, &p); else g.FillPath(&brush, &p);
            } else if (type == "triangle" || type == "diamond" || type == "star" || type == "pentagon" || type == "hexagon") {
                auto pts = EaselJsonToPoints(obj->at("points"));
                if (pts.size() >= 3) {
                    std::vector<Gdiplus::PointF> gp;
                    gp.reserve(pts.size());
                    for (const auto& pt : pts) gp.emplace_back(static_cast<float>(pt.x), static_cast<float>(pt.y));
                    if (outline) g.DrawPolygon(&pen, gp.data(), static_cast<int>(gp.size()));
                    else g.DrawPolygon(&pen, gp.data(), static_cast<int>(gp.size()));
                }
            } else if (type == "arrow") {
                auto pts = EaselJsonToPoints(obj->at("points"));
                if (pts.size() >= 2) DrawArrow(g, pts.front(), pts.back(), stroke, col);
            } else {
                auto pts = EaselJsonToPoints(obj->at("points"));
                Gdiplus::GraphicsPath p;
                BuildSmoothPath(p, pts);
                g.DrawPath(&pen, &p);
            }
        }

        if (selSet.count(id)) {
            DrawSelectionHandles(g, *obj, r, accentCol, bgColor);
        }
    }

    // Snap guides
    Gdiplus::Pen guidePen(accentCol, 1.0f);
    for (const auto& guide : guides) {
        if (guide.axis == 1) {
            g.DrawLine(&guidePen, 0.0f, static_cast<float>(guide.position),
                       static_cast<float>(doc->canvasWidth()), static_cast<float>(guide.position));
        } else {
            g.DrawLine(&guidePen, static_cast<float>(guide.position), 0.0f,
                       static_cast<float>(guide.position), static_cast<float>(doc->canvasHeight()));
        }
    }

    // Marquee selection box
    if (hasMarquee && marquee.w > 1.0 && marquee.h > 1.0) {
        Gdiplus::SolidBrush fill(Gdiplus::Color(14, accentCol.GetR(), accentCol.GetG(), accentCol.GetB()));
        Gdiplus::Pen stroke(accentCol, 1.0f);
        g.FillRectangle(&fill, static_cast<float>(marquee.x), static_cast<float>(marquee.y),
                        static_cast<float>(marquee.w), static_cast<float>(marquee.h));
        g.DrawRectangle(&stroke, static_cast<float>(marquee.x), static_cast<float>(marquee.y),
                        static_cast<float>(marquee.w), static_cast<float>(marquee.h));
    }

    return true;
}

} // namespace SL
