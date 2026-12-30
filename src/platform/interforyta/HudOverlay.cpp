#include "platform/interforyta/HudOverlay.hpp"

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <memory>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>

#include "core/command/UICommandBus.hpp"
#include "core/data/DataRegistry.hpp"
#include "core/ui/HudMetrics.hpp"

namespace rts::platform::interforyta {
    using namespace hud;
    using core::render::HudSelectionKind;

    namespace {
        // Made by scripts/ui_sheets.py. Texture paths start in the folder of the borrowed set.
        constexpr const char* kPanel = "../../art/ui/panel.png";
        constexpr const char* kButtonRegular = "../../art/ui/button.png";
        constexpr const char* kButtonHeld = "../../art/ui/button_held.png";
        constexpr const char* kEmblem = "../../art/ui/emblem.png";
        constexpr const char* kArmyIcon = "../../art/ui/army.png";
        constexpr const char* kAttackIcon = "../../art/ui/attack.png";
        constexpr const char* kArmorIcon = "../../art/ui/armor.png";
        constexpr const char* kDefaultCommandIcon = "command.default";
        constexpr const char* kIdleWorkerIcon = "command.gather";
        using Type = core::ui::HudTypography;
        // The list of a building beside its numbers: five places in a row.
        constexpr float kCell = 36.0f, kCellGap = 5.0f;
        constexpr int kMaxCells = 5;
        constexpr float kListWidth = kCell * kMaxCells + kCellGap * (kMaxCells - 1);

        std::string formatNumber(const int value) {
            std::string text = std::to_string(value);
            for (int insertAt = static_cast<int>(text.size()) - 3; insertAt > 0; insertAt -= 3) {
                text.insert(static_cast<std::size_t>(insertAt), ",");
            }
            return text;
        }

        std::string formatRounded(const float value) {
            return std::to_string(static_cast<int>(std::lround(value)));
        }

        std::string text(const std::string& key) {
            return core::data::DataRegistry::global().text(key);
        }

        // The text with its places filled in, in the order given.
        std::string text(const char* key, std::initializer_list<std::pair<std::string_view, std::string>> values) {
            std::string result = text(key);
            for (const auto& [placeholder, value] : values) {
                core::data::fillIn(result, placeholder, value);
            }
            return result;
        }

        const core::data::SpriteClip* commandIcon(const std::string& key) {
            const auto& registry = core::data::DataRegistry::global();
            const auto* clip = registry.sprite(key);
            return clip ? clip : registry.sprite(kDefaultCommandIcon);
        }

        TextureAsset* portraitArt(TextureStore& textures, const core::render::HudPortrait& portrait) {
            // Prefer the data-driven portrait configured in units.json / buildings.json.
            if (TextureAsset* icon = textures.load(portrait.iconPath)) {
                return icon;
            }
            return portrait.unit.valid() ? textures.load(kEmblem) : nullptr;
        }

        UiColor buttonTint(const bool locked, const bool hovered) {
            return locked ? UiColor{120, 130, 134, 200} : hovered ? kWhite : UiColor{205, 210, 215, 255};
        }

        UiColor kindColor(const HudSelectionKind kind) {
            switch (kind) {
                case HudSelectionKind::Worker:     return kGas;
                case HudSelectionKind::CombatUnit: return kMineral;
                case HudSelectionKind::Building:   return {82, 145, 158, 255};
                case HudSelectionKind::Resource:   return kWarning;
                default:                           return {120, 130, 134, 255};
            }
        }

        // A world frame as large as fits, standing on the bottom of the box.
        void drawStanding(UiCanvas& canvas, const Box& box, const TextureRegion& sprite) {
            const auto& [texture, source] = sprite;
            if (!texture || source.w <= 0 || source.h <= 0) {
                return;
            }
            const float scale = std::min(box.width() / static_cast<float>(source.w),
                                         box.height() / static_cast<float>(source.h));
            const float w = static_cast<float>(source.w) * scale, h = static_cast<float>(source.h) * scale;
            const float x = box.min.x + (box.width() - w) * 0.5f;
            canvas.image(texture, static_cast<float>(source.x), static_cast<float>(source.y),
                         static_cast<float>(source.w), static_cast<float>(source.h),
                         {x, box.max.y - h}, {x + w, box.max.y});
        }

        // The selected unit's current world frame.
        void drawLivePortrait(UiCanvas& canvas, const Box& portrait, const TextureRegion& sprite) {
            const Box inner{{portrait.min.x + 14.0f, portrait.min.y + 12.0f},
                            {portrait.max.x - 14.0f, portrait.max.y - 10.0f}};
            // Opaque: the still portrait below would show through beside a wing that moves.
            canvas.fill(inner.min, inner.max, {5, 10, 15, 255});
            drawStanding(canvas, inner, sprite);
        }
    }

    HudOverlay::HudOverlay(core::command::UICommandBus& uiBus)
        : m_uiBus(uiBus) {
    }

    HudOverlay::Layout HudOverlay::layout(const Vector2D& screen, const float scale) {
        const auto places = core::ui::hudLayout(screen, scale);
        const auto boxOf = [](const core::model::Rect& rect) { return Box{rect.min(), rect.max()}; };
        return {boxOf(places.console), boxOf(places.minimap), boxOf(places.status), boxOf(places.command),
                boxOf(places.idleWorkers), places.compact};
    }

    std::vector<core::model::Rect> HudOverlay::areas(const Vector2D& screen, const float scale, const int idleWorkers) {
        const auto places = core::ui::hudLayout(screen, scale);
        std::vector<core::model::Rect> result{core::ui::scaled(places.console, scale)};
        if (idleWorkers > 0) {
            result.push_back(core::ui::scaled(places.idleWorkers, scale));
        }
        return result;
    }

    HudOverlay::Button HudOverlay::button(const std::string& id, const Box& box) {
        if (m_mouse.leftPressed && box.contains(m_mouse.leftPressPosition)) {
            m_heldId = id;
        }
        Button result;
        const bool inside = box.contains(m_mouse.position);
        result.hovered = inside && (m_heldId.empty() || m_heldId == id);
        result.held = m_heldId == id;
        // Judged where the button went up: by the time the frame is drawn the cursor may have left.
        result.clicked = result.held && m_mouse.leftReleased && box.contains(m_mouse.leftReleasePosition);
        return result;
    }

    void HudOverlay::draw(UiCanvas& canvas, const win32::MouseFrame& mouse,
                          const core::render::UpdateHudResources& resources,
                          const core::render::UpdateHudSelection& selection,
                          const core::render::UpdateMinimap& minimap, const core::render::UpdateHudNotice& notice,
                          const TextureRegion& liveSprite, const int idleWorkers, const float scale) {
        // Everything below counts in units of the design, the mouse too.
        m_mouse = mouse;
        for (auto* at : {&m_mouse.position, &m_mouse.leftPressPosition, &m_mouse.leftReleasePosition, &m_mouse.rightPressPosition}) {
            *at = *at / scale;
        }
        canvas.setScale(scale);
        m_tooltip.reset();
        if (m_mouse.leftPressed) {
            m_heldId.clear();
        }

        const Layout panels = layout(canvas.size() * scale, scale);
        canvas.fill(panels.console.min, panels.console.max, kConsoleFill);
        canvas.horizontalLine(0.0f, panels.console.max.x, panels.console.min.y - 1.0f, kPanelEdge, 2.0f);
        drawResources(canvas, resources);
        // Dark below the light text, so the line reads on grass and on water.
        const float noticeSize = notice.important ? Type::warning : Type::systemMessage;
        const Vector2D noticeAt{panels.console.max.x * 0.5f, panels.console.min.y - 26.0f - noticeSize};
        const float noticeRoom = canvas.size().x - 40.0f;
        canvas.hudText(noticeAt + Vector2D{2.0f, 2.0f}, {0, 0, 0, 220}, notice.text, noticeSize, UiCanvas::Align::Center, noticeRoom);
        canvas.hudText(noticeAt, kWarning, notice.text, noticeSize, UiCanvas::Align::Center, noticeRoom);

        TextureAsset* frame = canvas.textures().load(kPanel);
        drawPanelFrame(canvas, panels.minimap, text("hud.minimap"), frame);
        drawPanelFrame(canvas, panels.status, text("hud.selection"), frame);
        drawPanelFrame(canvas, panels.command, text("hud.commands"), frame);

        drawMinimapPanel(canvas, panels.minimap, minimap);
        if (selection.selectedCount > 1) {
            drawPortraitGrid(canvas, panels.status, selection);
        } else {
            drawSingleSelection(canvas, panels.status, panels.compact, selection, liveSprite);
        }
        drawCommandCard(canvas, panels.command, selection);
        if (idleWorkers > 0) {
            drawIdleWorkers(canvas, panels.idleWorkers, idleWorkers);
        }
        // Always over the command card, wherever the button is: clear of the notice and of the other buttons.
        if (m_tooltip) {
            drawTooltip(canvas, *m_tooltip, {panels.command.max.x, panels.console.min.y - 10.0f},
                        std::min(std::max(panels.command.width(), 400.0f), canvas.size().x - 32.0f));
        }

        if (m_mouse.leftReleased) {
            m_heldId.clear();
        }
    }

    void HudOverlay::drawResources(UiCanvas& canvas, const core::render::UpdateHudResources& shown) const {
        const auto& resources = shown.resources;
        const bool showsRemains = shown.mostRemains > 0;
        const bool showsPacts = shown.pacts >= 0;
        // HUD ADJUST: top-right resource pills are positioned and spaced in this block. As wide as their words
        // need, but not narrower than this: they must not move with every trip of a worker.
        constexpr float kLeast = 152.0f, kHeight = 38.0f, kTop = 12.0f, kGap = 10.0f;
        struct Pill {
            std::string label, value;
            float size;
            UiColor color;
            const core::data::SpriteClip* icon;
            UiColor valueColor;
        };
        std::vector<Pill> pills;
        const auto pill = [&](std::string label, std::string value, const UiColor color,
                              const core::data::SpriteClip* icon, const UiColor valueColor = kTextMain,
                              const float size = Type::resourceAmount) {
            pills.push_back({std::move(label), std::move(value), size, color, icon, valueColor});
        };

        const auto& registry = core::data::DataRegistry::global();
        // Population at/over capacity blocks new production: flag it red.
        const bool supplyCapped = resources.foodUsed >= resources.foodCapacity;
        const core::data::SpriteClip army{.texture = kArmyIcon};
        if (showsRemains) {
            pill(text("hud.remains"), std::to_string(resources.remains) + "/" + std::to_string(shown.mostRemains), kPanelHigh,
                 registry.sprite("world.remains"));
        }
        if (showsPacts) {
            pill(text("hud.pacts"), std::to_string(shown.pacts), kPanelHigh, registry.sprite("command.descend"));
        }
        pill(text("hud.gold"), formatNumber(resources.gold), kMineral, registry.sprite("resource.gold.6"));
        pill(text("hud.mana"), formatNumber(resources.mana), kGas, registry.sprite("resource.mana"));
        pill(text("hud.supply"), std::to_string(resources.foodUsed) + "/" + std::to_string(resources.foodCapacity), kWarning,
             registry.sprite("resource.meat"), supplyCapped ? kDanger : kTextMain, Type::population);
        pill(text("hud.army"), formatNumber(resources.army), kPanelHigh, &army);

        float right = canvas.size().x - 16.0f;
        for (const auto& [label, value, size, color, icon, valueColor] : std::views::reverse(pills)) {
            const float width = std::max(kLeast, std::ceil(resourcePillWidth(canvas, label, value, size)));
            drawResourcePill(canvas, {{right - width, kTop}, {right, kTop + kHeight}}, label, value, size, color, icon, valueColor);
            right -= width + kGap;
        }
    }

    void HudOverlay::drawIdleWorkers(UiCanvas& canvas, const Box& box, const int count) {
        const Button state = button("idle_workers", box);
        drawButton(canvas, canvas.textures().load(state.held ? kButtonHeld : kButtonRegular), box, buttonTint(false, state.hovered));
        if (const auto* icon = core::data::DataRegistry::global().sprite(kIdleWorkerIcon)) {
            drawSpriteClip(canvas, *icon, box.inset(8.0f));  // 48 px: the 24 dots doubled
        }
        // On the picture, so with a dark edge like the notice.
        const auto label = [&](const Vector2D& at, const UiColor color, const std::string& text,
                               const UiCanvas::Align align, const float size) {
            canvas.hudText(at + Vector2D{1.0f, 1.0f}, {0, 0, 0, 220}, text, size, align);
            canvas.hudText(at, color, text, size, align);
        };
        label({box.min.x + 6.0f, box.min.y + 3.0f}, kWarning, "F1", UiCanvas::Align::Left, Type::hotkey);
        label({box.max.x - 7.0f, box.max.y - 25.0f}, kTextMain, std::to_string(count), UiCanvas::Align::Right, Type::idleCount);
        if (state.clicked) {
            m_uiBus.push(std::make_unique<core::command::SelectIdleWorkerCommand>());
        }
    }

    void HudOverlay::drawMinimapPanel(UiCanvas& canvas, const Box& panel, const core::render::UpdateMinimap& minimap) {
        drawMinimap(canvas, panel, minimap);

        // Left click or drag recenters the camera; right click issues a world order there.
        const Box area = minimapArea(panel, minimap);
        const auto send = [&](const Vector2D& at, const bool order) {
            const float u = std::clamp((at.x - area.min.x) / std::max(1.0f, area.width()), 0.0f, 1.0f);
            const float v = std::clamp((at.y - area.min.y) / std::max(1.0f, area.height()), 0.0f, 1.0f);
            m_uiBus.push(std::make_unique<core::command::MinimapCommand>(u, v, order));
        };
        const Button map = button("minimap", area);
        if (m_mouse.leftPressed && map.held) {
            m_lastMinimapDrag = m_mouse.leftPressPosition;
            send(m_lastMinimapDrag, false);
        }
        if (map.held && map.hovered && !(m_mouse.position == m_lastMinimapDrag)) {
            m_lastMinimapDrag = m_mouse.position;
            send(m_lastMinimapDrag, false);
        }
        if (m_mouse.rightPressed && area.contains(m_mouse.rightPressPosition)) {
            send(m_mouse.rightPressPosition, true);
        }
    }

    void HudOverlay::drawPortraitGrid(UiCanvas& canvas, const Box& status,
                                      const core::render::UpdateHudSelection& selection) {
        // A StarCraft-style grid of portraits with HP bars; clicking one selects just that unit.
        const bool building = selection.kind == HudSelectionKind::Building;
        const float top = status.min.y + kPanelHead + 2.0f;
        const Box inside{{status.min.x + 16.0f, top}, {status.max.x - 16.0f, status.max.y - 12.0f}};
        // Buildings of one type train together: their list keeps its place at the right.
        const float listLeft = std::max(inside.min.x + inside.width() * 0.4f, inside.max.x - kListWidth);
        const Box grid{inside.min, {building ? listLeft - 16.0f : inside.max.x, inside.max.y}};
        const int count = static_cast<int>(selection.portraits.size());
        if (count == 0) {
            return;
        }
        // As large as they fit. A whole army can be more than there are portraits, so there is room for the rest.
        constexpr float kGap = 5.0f, kLargest = 56.0f, kRest = 52.0f;
        const float room = grid.width() - (selection.selectedCount > count ? kRest : 0.0f);
        int columns = 1;
        float cell = 0.0f;
        for (int wide = 1; wide <= count; ++wide) {
            const int high = (count + wide - 1) / wide;
            const float fits = std::floor(std::min({kLargest,
                (room - kGap * static_cast<float>(wide - 1)) / static_cast<float>(wide),
                (grid.height() - kGap * static_cast<float>(high - 1)) / static_cast<float>(high)}));
            if (fits > cell) {
                cell = fits;
                columns = wide;
            }
        }
        const int rows = (count + columns - 1) / columns;
        if (cell < 8.0f) {
            return;
        }

        for (int i = 0; i < count; ++i) {
            const auto& portrait = selection.portraits[static_cast<std::size_t>(i)];
            const Vector2D min{grid.min.x + static_cast<float>(i % columns) * (cell + kGap),
                               grid.min.y + static_cast<float>(i / columns) * (cell + kGap)};
            const Box box{min, {min.x + cell, min.y + cell}};
            const Button state = button("portrait" + std::to_string(i), box);

            canvas.fill(box.min, box.max, kPanelDark);
            canvas.image(portraitArt(canvas.textures(), portrait),
                         {box.min.x + 3.0f, box.min.y + 3.0f}, {box.max.x - 3.0f, box.max.y - 8.0f});
            canvas.frame(box.min, box.max, state.hovered ? kWhite : kindColor(portrait.kind), state.hovered ? 2.0f : 1.0f);
            const float ratio = std::clamp(portrait.hp01, 0.0f, 1.0f);
            canvas.fill({box.min.x + 2.0f, box.max.y - 6.0f},
                        {box.min.x + 2.0f + (cell - 4.0f) * ratio, box.max.y - 2.0f}, healthColor(ratio));
            if (state.clicked) {
                m_uiBus.push(std::make_unique<core::command::SelectEntityUICommand>(
                    portrait.entityIndex, portrait.entityGeneration));
            }
        }
        if (selection.selectedCount > count) {
            canvas.hudText({grid.min.x + static_cast<float>(columns) * (cell + kGap) + 4.0f,
                            grid.min.y + static_cast<float>(rows) * (cell + kGap) - 26.0f},
                           kTextMain, "+" + std::to_string(selection.selectedCount - count), Type::population);
        }
        if (building) {
            drawProduction(canvas, {{listLeft, inside.min.y}, inside.max}, selection);
        }
    }

    void HudOverlay::drawSingleSelection(UiCanvas& canvas, const Box& status, const bool compact,
                                         const core::render::UpdateHudSelection& selection,
                                         const TextureRegion& liveSprite) {
        auto& textures = canvas.textures();
        const float top = status.min.y + kPanelHead + 2.0f, bottom = status.max.y - 12.0f;
        const Box portrait{{status.min.x + 16.0f, top}, {status.min.x + 16.0f + (compact ? 96.0f : 136.0f), bottom - 16.0f}};
        // Only one of the two pictures: they differ in size, so the lower one would look out behind the other.
        const bool live = selection.selectedCount == 1 && liveSprite.texture &&
                          liveSprite.source.w > 0 && liveSprite.source.h > 0;
        drawPortrait(canvas, portrait, live ? nullptr : selection.portraits.empty()
            ? textures.load(kEmblem) : portraitArt(textures, selection.portraits.front()));
        if (live) {
            drawLivePortrait(canvas, portrait, liveSprite);
        }
        if (selection.hasPrimaryUnit && selection.maxHp > 0.0f) {
            const float ratio = std::clamp(selection.hp / selection.maxHp, 0.0f, 1.0f);
            drawBar(canvas, {portrait.min.x, portrait.max.y + 6.0f}, {portrait.width(), 10.0f}, ratio, healthColor(ratio));
        }

        const Vector2D info{portrait.max.x + (compact ? 14.0f : 22.0f), top + (compact ? 0.0f : 2.0f)};
        const float right = status.max.x - 18.0f, room = right - info.x;
        if (!selection.hasPrimaryUnit) {
            canvas.hudText(info, kTextDim, text("hud.nothing_selected"), Type::base, UiCanvas::Align::Left, room);
            return;
        }

        // HUD ADJUST: beside the numbers is a column for what a building trains or what a unit is good against,
        // if both have room. Otherwise the list goes under the health, and the rest into a tooltip.
        const bool isBuilding = selection.kind == HudSelectionKind::Building;
        const bool isResource = selection.kind == HudSelectionKind::Resource;
        constexpr float kNumbers = 290.0f;
        const bool hasColumn = room >= kNumbers + 16.0f + kListWidth;
        const float numbers = !hasColumn ? room : isBuilding ? room - kListWidth - 16.0f : std::min(room * 0.5f, 440.0f);

        float y = info.y;
        const auto line = [&](const UiColor color, const std::string& words, const float size) {
            canvas.hudText({info.x, y}, color, words, size, UiCanvas::Align::Left, numbers);
            y += std::ceil(size * (compact ? 1.3f : 1.45f));
        };
        line(kTextMain, selection.primaryName, isBuilding ? Type::buildingName : Type::unitName);
        if (!isResource) {
            line(kTextDim, selection.action, Type::effects);
        }
        line(kTextMain, text(isResource ? "hud.remaining" : "hud.hp",
                             {{"{hp}", formatRounded(selection.hp)}, {"{max}", formatRounded(selection.maxHp)}}) +
             (selection.maxMp > 0 ? "   " + text("hud.mp", {{"{mp}", std::to_string(selection.mp)},
                                                               {"{max}", std::to_string(selection.maxMp)}}) : ""), Type::health);
        if (selection.hasCombatStats) {
            constexpr float kIcon = 18.0f, kAfterIcon = 24.0f, kGap = 16.0f;
            float x = info.x;
            const auto stat = [&](const char* icon, const UiColor fallback, const std::string& words) {
                drawStatIcon(canvas, {x, y - 1.0f}, textures.load(icon), fallback);
                canvas.hudText({x + kAfterIcon, y}, kTextMain, words, Type::stats);
                x += kAfterIcon + canvas.hudTextWidth(words, Type::stats) + kGap;
            };
            static_assert(kIcon < kAfterIcon);
            if (selection.armed) {
                stat(kAttackIcon, kWarning, formatRounded(selection.attackDamage) +
                     (selection.attackBonus > 0.0f ? " +" + formatRounded(selection.attackBonus) : ""));
            }
            stat(kArmorIcon, kMineral, formatRounded(selection.armor));
            // Without a weapon it is how far the unit helps others.
            canvas.hudText({x, y}, kTextDim, text("hud.range", {{"{range}", formatRounded(selection.attackRange)}}) +
                           (selection.groundOnly ? text("hud.ground_only") : ""), Type::range, UiCanvas::Align::Left,
                           info.x + numbers - x);
            y += std::ceil(Type::stats * (compact ? 1.35f : 1.55f));
        }

        const bool busy = selection.underConstruction || selection.trainQueueCount > 0;
        if (isBuilding && !hasColumn && busy) {
            drawProduction(canvas, {{info.x, y}, {right, bottom}}, selection);
        } else {
            canvas.hudParagraph({info.x, y}, {info.x + numbers, bottom + 4.0f}, kTextMain, selection.about, Type::effects);
            if (isBuilding && hasColumn) {
                drawProduction(canvas, {{right - kListWidth, info.y}, {right, bottom}}, selection);
            }
        }

        const std::string strong = selection.strongAgainst.empty() ? std::string{}
            : text("hud.strong", {{"{units}", selection.strongAgainst}});
        const std::string weak = selection.weakAgainst.empty() ? std::string{}
            : text("hud.weak", {{"{units}", selection.weakAgainst}});
        if (hasColumn && !isBuilding) {
            // Whole lines only. The second list begins where the first one ends.
            const float left = info.x + numbers + 20.0f, row = Type::effects * 1.33f;
            const float half = std::floor((bottom - info.y) * 0.5f / row) * row;
            const float used = strong.empty() ? 0.0f
                : std::min(half, static_cast<float>(wrapped(canvas, strong, Type::effects, (right - left) * 0.97f).size()) * row);
            canvas.hudParagraph({left, info.y}, {right, info.y + used + 2.0f}, kGas, strong, Type::effects);
            canvas.hudParagraph({left, info.y + used + 4.0f}, {right, bottom + 6.0f}, kWarning, weak, Type::effects);
        } else if (!strong.empty() || !weak.empty()) {
            if (status.contains(m_mouse.position) && m_heldId.empty()) {
                core::render::HudTooltip more{.title = selection.primaryName};
                for (const auto& words : {selection.about, strong, weak}) {
                    if (!words.empty()) more.lines.push_back({words});
                }
                m_tooltip = std::move(more);
            }
        }
    }

    void HudOverlay::drawProduction(UiCanvas& canvas, const Box& area, const core::render::UpdateHudSelection& selection) {
        // Little height: only the waiting ones and the bar. The command card shows what can be trained anyway.
        const bool small = area.height() < 150.0f;
        const float cell = small && area.height() < 100.0f ? 28.0f : kCell;
        const float width = std::min(area.width(), kListWidth);
        constexpr float kLabel = Type::queue + 5.0f, kBar = 12.0f;
        float y = area.min.y;
        const auto cellAt = [&](const int index) {
            const float x = area.min.x + static_cast<float>(index) * (cell + kCellGap);
            return Box{{x, y}, {x + cell, y + cell}};
        };
        const auto drawCell = [&](const Box& box, const std::string& iconKey, const bool locked,
                                  const bool hovered, const float progress) {
            canvas.fill(box.min, box.max, kPanelDark);
            if (const auto* clip = commandIcon(iconKey)) {
                drawSpriteClip(canvas, *clip, {{box.min.x + 3.0f, box.min.y + 2.0f}, {box.max.x - 3.0f, box.max.y - 6.0f}},
                               locked ? UiColor{140, 148, 150, 190} : kWhite);
            }
            canvas.fill({box.min.x + 2.0f, box.max.y - 5.0f},
                        {box.min.x + 2.0f + (cell - 4.0f) * std::clamp(progress, 0.0f, 1.0f), box.max.y - 2.0f}, kWarning);
            canvas.frame(box.min, box.max, hovered ? kWhite : (locked ? kTextDim : kPanelEdge), hovered ? 2.0f : 1.0f);
        };
        const int places = std::clamp(static_cast<int>((width + kCellGap) / (cell + kCellGap)), 1, kMaxCells);

        if (!small && !selection.trainOptions.empty() && selection.takesOrders) {
            canvas.hudText({area.min.x, y}, kTextDim, text("hud.produces"), Type::queue);
            y += kLabel;
            // What it only begins is in the command card and would not fit here.
            const auto here = std::ranges::count(selection.trainOptions, false,
                                                 &core::render::HudTrainOption::finishedElsewhere);
            const int options = std::min(static_cast<int>(here), places);
            for (int i = 0; i < options; ++i) {
                const auto& option = selection.trainOptions[static_cast<std::size_t>(i)];
                const Box box = cellAt(i);
                const Button state = button("produce" + std::to_string(i), box);
                drawCell(box, option.iconKey, option.locked, state.hovered && !option.locked, 0.0f);
                if (state.hovered) {
                    m_tooltip = option.tooltip;
                }
                if (state.clicked) {
                    activate(trainButton(option));
                }
            }
            y += cell + 7.0f;
        }
        if (!selection.trainQueue.empty()) {
            if (area.height() >= 100.0f) {
                canvas.hudText({area.min.x, y}, kTextDim,
                               text("hud.queue", {{"{count}", std::to_string(selection.trainQueue.size())},
                                                  {"{capacity}", std::to_string(selection.trainQueueCapacity)}}),
                               Type::queue, UiCanvas::Align::Left, width);
                y += kLabel;
            }
            const int queued = std::min(static_cast<int>(selection.trainQueue.size()), places);
            for (int i = 0; i < queued; ++i) {
                const auto& item = selection.trainQueue[static_cast<std::size_t>(i)];
                drawCell(cellAt(i), item.iconKey, false, false, item.progress01);
            }
            y += cell + 4.0f;
        }

        // Construction hides training: a building cannot do both.
        if (selection.underConstruction || selection.trainQueueCount > 0) {
            const std::string label = selection.underConstruction ? text("hud.constructing")
                : selection.researching ? text("hud.researching", {{"{name}", selection.trainQueue.front().label}})
                : text("hud.training", {{"{count}", std::to_string(selection.trainQueueCount)}});
            const float ratio = selection.underConstruction ? selection.buildProgress01 : selection.trainProgress01;
            const UiColor color = selection.underConstruction ? kGas : kWarning;
            const float labelled = Type::progress + 5.0f + kBar;
            if (area.max.y - y >= labelled) {
                drawLabeledProgress(canvas, {area.min.x, std::min(y + labelled + 4.0f, area.max.y) - kBar}, {width, kBar}, label, ratio, color);
            } else {
                // The place in the list shows how far it is. This says it again where there is room for it.
                drawBar(canvas, {area.min.x, area.max.y - 8.0f}, {width, 8.0f}, ratio, color);
            }
        }
    }

    HudOverlay::CommandButton HudOverlay::trainButton(const core::render::HudTrainOption& option,
                                                      const CommandButton::Kind kind) {
        return {option.label, option.iconKey, option.tooltip.hotkey, kind, {},
                option.unit, option.locked, &option.tooltip};
    }

    core::render::HudTooltip HudOverlay::tooltipOf(const CommandButton& command) {
        if (command.tooltip) {
            return *command.tooltip;
        }
        // The texts go by the name of the icon. The two buttons that cancel share theirs.
        const auto& registry = core::data::DataRegistry::global();
        const std::string key = command.kind == CommandButton::Kind::CloseBuildMenu
            ? "command.close_build_menu" : command.iconKey;
        core::render::HudTooltip tooltip{.title = registry.text(key), .hotkey = command.hotkey};
        const std::string about = registry.text(key + ".about");
        for (const auto line : std::views::split(about, '\n')) {
            tooltip.lines.push_back({std::string(std::string_view(line))});
        }
        return tooltip;
    }

    std::vector<HudOverlay::CommandButton> HudOverlay::commandButtons(
        const core::render::UpdateHudSelection& selection) const {
        using Action = core::command::GameplayInputAction;
        using Kind = CommandButton::Kind;
        const CommandButton move{text("command.move"), "command.move", "M", Kind::Action, Action::Move};
        const CommandButton stop{text("command.stop"), "command.stop", "S", Kind::Action, Action::Stop};
        const CommandButton hold{text("command.hold"), "command.hold", "H", Kind::Action, Action::HoldPosition};
        const CommandButton attackMove{text("command.attack_move"), "command.attack_move", "A", Kind::Action, Action::AttackMove};

        std::vector<CommandButton> commands;
        if (!selection.takesOrders) {
            return commands;
        }
        switch (selection.kind) {
            case HudSelectionKind::Building:
                // One button per trainable unit.
                if (selection.hasQueue) {
                    for (const auto& option : selection.trainOptions) {
                        commands.push_back(trainButton(option));
                    }
                }
                for (const auto& option : selection.researchOptions) commands.push_back(trainButton(option));
                if (selection.mendOption) {
                    commands.push_back(trainButton(*selection.mendOption, Kind::Action));
                    commands.back().action = Action::MendBuilding;
                }
                if (selection.showsAutoRepair) {
                    commands.push_back({text(selection.autoRepairs ? "command.auto_repair_on" : "command.auto_repair_off"),
                                        "command.auto_repair", "", Kind::Action, Action::AutoRepair});
                }
                if (selection.showsDescend) {
                    commands.push_back({text("command.descend"), "command.descend", "", Kind::Action, Action::Descend, {},
                                        selection.descendLocked});
                }
                if (selection.showsHoldPacts) {
                    commands.push_back({text(selection.holdsPacts ? "command.pacts_held" : "command.pacts_called"),
                                        "command.hold_pacts", "", Kind::Action, Action::HoldPacts});
                }
                commands.push_back({text("command.cancel"), "command.cancel", "C", Kind::Action, Action::CancelProduction});
                break;
            case HudSelectionKind::Worker:
                if (selection.buildMenuOpen) {
                    for (const auto& option : selection.buildOptions) {
                        if (option.research != selection.buildMenuResearch) continue;
                        commands.push_back({option.label, option.iconKey, option.tooltip.hotkey, Kind::SelectBuild,
                                            {}, option.building, option.locked, &option.tooltip});
                    }
                    commands.push_back({text("command.cancel"), "command.cancel", "Esc", Kind::CloseBuildMenu});
                } else {
                    // Those of a race whose buildings heal in another way only finish what is being built.
                    const std::string repair = selection.canRepair ? "command.repair" : "command.finish";
                    commands = {move, stop, hold,
                                {text("command.gather"), "command.gather", "G", Kind::Action, Action::Gather},
                                {text("command.build"), "command.build", "B", Kind::OpenBuildMenu, Action::Build},
                                {text(repair), repair, "R", Kind::Action, Action::Repair},
                                attackMove};
                    // A race with more buildings than one page has room for keeps some apart.
                    if (std::ranges::contains(selection.buildOptions, true, &core::render::HudBuildOption::research)) {
                        commands.push_back({text("command.research_menu"), "command.research_menu", "", Kind::OpenResearchMenu});
                    }
                    if (selection.laborerOption) {
                        commands.push_back(trainButton(*selection.laborerOption, Kind::Action));
                        commands.back().action = Action::CallLaborer;
                    }
                }
                break;
            case HudSelectionKind::CombatUnit:
                commands = {move, stop, hold, attackMove,
                            {text("command.patrol"), "command.patrol", "P", Kind::Action, Action::Patrol}};
                if (selection.canRepair) {
                    commands.push_back({text("command.repair"), "command.repair", "R", Kind::Action, Action::Repair});
                }
                // The card has nine places. What spirits can do together comes before what a right
                // click and the P key do as well.
                if (selection.fuseOptions.size() + selection.abilities.size() + (selection.showsSplit ? 1 : 0) + commands.size() > 9) {
                    commands = {stop, hold, attackMove};
                }
                for (const auto& option : selection.abilities) {
                    commands.push_back({option.label, option.iconKey, option.tooltip.hotkey, Kind::SelectAbility, {},
                                        option.ability, option.locked, &option.tooltip, option.runsItself});
                }
                for (const auto& option : selection.fuseOptions) {
                    if (commands.size() == 9) break;
                    commands.push_back(trainButton(option, Kind::SelectFusion));
                }
                if (selection.showsSplit && commands.size() < 9) {
                    commands.push_back({text("command.split"), "command.split", "", Kind::Action, Action::Split, {},
                                        selection.splitLocked});
                }
                break;
            case HudSelectionKind::Resource:
            case HudSelectionKind::None:
                break;
        }
        return commands;
    }

    void HudOverlay::drawCommandCard(UiCanvas& canvas, const Box& panel,
                                     const core::render::UpdateHudSelection& selection) {
        // HUD ADJUST: command button grid, three columns.
        constexpr float kGap = 6.0f, kName = Type::commandButton + 6.0f;
        const float gridTop = panel.min.y + kPanelHead + 2.0f;
        const float cellW = (panel.width() - 28.0f - kGap * 2.0f) / 3.0f;
        const float cellH = (panel.max.y - gridTop - 14.0f - kGap * 2.0f) / 3.0f;
        TextureAsset* regular = canvas.textures().load(kButtonRegular);
        TextureAsset* pressed = canvas.textures().load(kButtonHeld);

        const auto commands = commandButtons(selection);
        for (std::size_t i = 0; i < commands.size(); ++i) {
            const auto& command = commands[i];
            const Vector2D min{panel.min.x + 14.0f + static_cast<float>(i % 3) * (cellW + kGap),
                               gridTop + static_cast<float>(i / 3) * (cellH + kGap)};
            const Box box{min, {min.x + cellW, min.y + cellH}};
            const Button state = button("command" + std::to_string(i), box);

            drawButton(canvas, state.held && !command.locked ? pressed : regular, box,
                       buttonTint(command.locked, state.hovered));
            if (const auto* clip = commandIcon(command.iconKey)) {
                // Above the name.
                const float size = std::max(cellH - kName - 3.0f, 14.0f);
                const Vector2D iconMin{min.x + (cellW - size) * 0.5f, box.max.y - kName - size};
                drawSpriteClip(canvas, *clip, {iconMin, {iconMin.x + size, iconMin.y + size}},
                               command.locked ? UiColor{140, 148, 150, 200} : kWhite);
            }
            canvas.hudText({min.x + cellW * 0.5f, box.max.y - kName}, command.locked ? kTextDim : kTextMain,
                           command.label, Type::commandButton, UiCanvas::Align::Center, cellW - 10.0f);
            canvas.hudText({min.x + 9.0f, min.y + 5.0f}, command.locked ? kTextDim : kWarning, command.hotkey, Type::hotkey);

            if (command.runsItself) {
                canvas.frame(box.min, box.max, kWarning, 2.0f);
            }

            if (state.hovered) {
                m_tooltip = tooltipOf(command);
            }
            if (command.kind == CommandButton::Kind::SelectAbility && m_mouse.rightPressed &&
                box.contains(m_mouse.rightPressPosition)) {
                m_uiBus.push(std::make_unique<core::command::AbilitySelectCommand>(command.target, true));
            }
            if (state.clicked) {
                activate(command);
            }
        }
    }

    void HudOverlay::activate(const CommandButton& command) {
        // A locked button is reported like any other: the game answers with the reason.
        switch (command.kind) {
            case CommandButton::Kind::Action:
                m_uiBus.push(std::make_unique<core::command::GameplayInputCommand>(command.action));
                break;
            case CommandButton::Kind::OpenBuildMenu:
            case CommandButton::Kind::OpenResearchMenu:
            case CommandButton::Kind::CloseBuildMenu:
                m_uiBus.push(std::make_unique<core::command::ShowBuildMenuCommand>(
                    command.kind != CommandButton::Kind::CloseBuildMenu,
                    command.kind == CommandButton::Kind::OpenResearchMenu));
                break;
            case CommandButton::Kind::SelectBuild:
                m_uiBus.push(std::make_unique<core::command::BuildMenuSelectCommand>(command.target));
                break;
            case CommandButton::Kind::SelectFusion:
                m_uiBus.push(std::make_unique<core::command::FuseMenuSelectCommand>(command.target));
                break;
            case CommandButton::Kind::SelectAbility:
                m_uiBus.push(std::make_unique<core::command::AbilitySelectCommand>(command.target, false));
                break;
            case CommandButton::Kind::SelectTrain:
                m_uiBus.push(std::make_unique<core::command::TrainMenuSelectCommand>(command.target));
                break;
        }
    }
}
