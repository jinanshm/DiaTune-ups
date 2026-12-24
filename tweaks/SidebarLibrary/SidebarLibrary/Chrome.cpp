#include "Library.h"
#include "../Common/Platform.h"

#include <algorithm>
#include <cmath>

namespace SL {

void LibraryController::UpdateChromeSurface() {
    if (!m_root || !m_chromeCanvas) return;

    double w = m_root.ActualWidth();
    double h = m_root.ActualHeight();
    if (w <= 0) w = m_expandedWidth;
    if (h <= 0) h = 800;

    bool light = IsLightTheme();

    // O(1) fast path: skip updating brushes when dimensions and theme are unchanged.
    static double s_lastW = -1.0, s_lastH = -1.0;
    static bool s_lastLight = false;
    static bool s_lastTransp = false;
    static mux::FrameworkElement s_lastRoot{nullptr};
    if (s_lastRoot == m_root && std::fabs(s_lastW - w) < 0.5 && std::fabs(s_lastH - h) < 0.5 &&
        s_lastLight == light && s_lastTransp == m_chromeUseTransparentBg) {
        return;
    }
    s_lastRoot = m_root;
    s_lastW = w;
    s_lastH = h;
    s_lastLight = light;
    s_lastTransp = m_chromeUseTransparentBg;

    // Seamless native sidebar look (Zen Browser style inside Dia's own expanded sidebar):
    // NO straight vertical cut line, NO white rounded card slab, NO corner wedge.
    // Only stay transparent when Dia's own sidebar actually fills m_expandedWidth;
    // otherwise fill with Dia's exact sampled SidebarFloatingTint color so the page
    // never bleeds through underneath Library.
    wui::Color seamlessBg{0, 0, 0, 0};
    if (!m_chromeUseTransparentBg) {
        // Sample Dia's SidebarFloatingTint and blend it softly over Dia's window base
        // color (never use raw tint stop at A=255 — that turns soft sand into bright mustard!).
        wui::Color base = light ? wui::Color{255, 246, 244, 240} : wui::Color{255, 28, 28, 32};
        wui::Color tint = light ? wui::Color{255, 212, 198, 168} : wui::Color{255, 48, 48, 56};
        bool gotTint = false;
        auto* host = GetHost();
        if (host && host->findNodes && host->nodeObject) {
            uint64_t handles[4]{};
            int n = host->findNodes(L"SidebarFloatingTint", handles, 4);
            for (int i = 0; i < n; ++i) {
                void* raw = host->nodeObject(handles[i]);
                if (!raw) continue;
                winrt::Windows::Foundation::IInspectable insp{nullptr};
                winrt::attach_abi(insp, raw);
                if (auto b = insp.try_as<muxc::Border>()) {
                    if (auto solid = b.Background().try_as<muxm::SolidColorBrush>()) {
                        tint = solid.Color();
                        gotTint = true;
                        break;
                    } else if (auto lin = b.Background().try_as<muxm::LinearGradientBrush>(); lin && lin.GradientStops().Size() > 0) {
                        tint = lin.GradientStops().GetAt(0).Color();
                        gotTint = true;
                        break;
                    }
                }
            }
        }
        if (gotTint) {
            double alpha = light ? 0.24 : 0.18;
            auto mix = [alpha](uint8_t bg, uint8_t fg) -> uint8_t {
                return static_cast<uint8_t>(std::clamp(std::lround(bg * (1.0 - alpha) + fg * alpha), 0L, 255L));
            };
            seamlessBg = {255, mix(base.R, tint.R), mix(base.G, tint.G), mix(base.B, tint.B)};
        } else {
            seamlessBg = light ? wui::Color{255, 232, 220, 188} : wui::Color{255, 32, 32, 36};
        }
    }

    if (m_railBg) {
        m_railBg.Width(w);
        m_railBg.Height(h);
        m_railBg.Background(MakeBrush(seamlessBg));
        muxc::Canvas::SetLeft(m_railBg, 0);
        muxc::Canvas::SetTop(m_railBg, 0);
    }

    // Hide all hard dividing chrome (panel slab, corner wedge, vertical cut line)
    if (m_panelBg) {
        m_panelBg.Visibility(mux::Visibility::Collapsed);
    }
    if (m_curveOutsidePath) {
        m_curveOutsidePath.Visibility(mux::Visibility::Collapsed);
    }
    if (m_curvePath) {
        m_curvePath.Visibility(mux::Visibility::Collapsed);
    }

    // Active category pill matches Zen Browser's soft translucent pill on the sidebar surface
    if (m_sectionHighlight) {
        m_sectionHighlight.Background(MakeBrush(LabelColor(light ? 22 : 30)));
        m_sectionHighlight.CornerRadius(mux::CornerRadius{12, 12, 12, 12});
    }

    // Soft translucent search box blended directly into the sidebar tint (no stark white box)
    if (m_searchChrome) {
        m_searchChrome.Background(MakeBrush(LabelColor(light ? 12 : 18)));
        m_searchChrome.BorderBrush(MakeBrush(LabelColor(light ? 20 : 28)));
    }
    if (m_searchBox) {
        m_searchBox.Foreground(MakeBrush(LabelColor(238)));
    }
    if (m_emptyText) {
        m_emptyText.Foreground(MakeBrush(SecondaryLabelColor()));
    }
}

} // namespace SL
