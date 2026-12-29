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

namespace rts::platform::interforyta {
    using namespace hud;
    using core::render::HudSelectionKind;

    namespace {
        // HUD ADJUST: swap these paths when testing different Tiny Swords HUD png pieces.
        constexpr const char* kWoodTable = "UI Elements/UI Elements/Wood Table/WoodTable.png";
        constexpr const char* kWoodSlots = "UI Elements/UI Elements/Wood Table/WoodTable_Slots.png";
        constexpr const char* kBannerSlots = "UI Elements/UI Elements/Banners/Banner_Slots.png";
        constexpr const char* kButtonRegular = "UI Elements/UI Elements/Buttons/SmallBlueSquareButton_Regular.png";
        constexpr const char* kButtonPressed = "UI Elements/UI Elements/Buttons/SmallBlueSquareButton_Pressed.png";
        constexpr const char* kAvatar = "UI Elements/UI Elements/Human Avatars/Avatars_01.png";
        constexpr const char* kSwords = "UI Elements/UI Elements/Swords/Swords.png";
        constexpr const char* kAttackIcon = "UI Elements/UI Elements/Icons/Icon_05.png";
        constexpr const char* kArmorIcon = "UI Elements/UI Elements/Icons/Icon_06.png";
        constexpr const char* kDefaultCommandIcon = "command.default";
        constexpr const char* kIdleWorkerSprite = "unit.pawn.blue.idle";
        constexpr float kMargin = 16.0f;
        constexpr float kNoticeTextSize = 24.0f;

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
            if (portrait.unit.valid()) {
                // One of the 25 Human Avatars, picked deterministically per unit type.
                const int index = static_cast<int>(portrait.unit.stableHash() % 25) + 1;
                return textures.load("UI Elements/UI Elements/Human Avatars/Avatars_" +
                                     std::string(index < 10 ? "0" : "") + std::to_string(index) + ".png");
            }
            return nullptr;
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

    HudOverlay::Layout HudOverlay::layout(const Vector2D& screen) {
        const float width = std::max(screen.x, 1280.0f);
        const float height = std::max(screen.y, 720.0f);
        // HUD ADJUST: section bounds of the lower console.
        const float top = height - std::clamp(height * 0.24f, 220.0f, 270.0f);
        const float minimapWidth = std::clamp(width * 0.18f, 285.0f, 340.0f);
        const float commandWidth = std::clamp(width * 0.22f, 360.0f, 420.0f);
        const float panelTop = top + kMargin, panelBottom = height - kMargin;

        Layout result;
        result.console = {{0.0f, top}, {width, height}};
        result.minimap = {{kMargin, panelTop}, {kMargin + minimapWidth, panelBottom}};
        result.command = {{width - commandWidth - kMargin, panelTop}, {width - kMargin, panelBottom}};
        result.status = {{result.minimap.max.x + kMargin, panelTop}, {result.command.min.x - kMargin, panelBottom}};
        // Above the minimap, clear of the strip along the border that scrolls the camera.
        constexpr float kIdleButton = 64.0f;
        const Vector2D idle{result.minimap.min.x + 8.0f, top - 12.0f - kIdleButton};
        result.idleWorkers = {idle, {idle.x + kIdleButton, idle.y + kIdleButton}};
        return result;
    }

    std::vector<core::model::Rect> HudOverlay::areas(const Vector2D& screen, const int idleWorkers) {
        const Layout panels = layout(screen);
        std::vector<core::model::Rect> result{{panels.console.min, panels.console.max}};
        if (idleWorkers > 0) {
            result.emplace_back(panels.idleWorkers.min, panels.idleWorkers.max);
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
                          const core::render::UpdateMinimap& minimap, const std::string& notice,
                          const TextureRegion& liveSprite, const int idleWorkers) {
        m_mouse = mouse;
        m_tooltip.reset();
        if (m_mouse.leftPressed) {
            m_heldId.clear();
        }

        const Layout panels = layout(canvas.size());
        canvas.fill(panels.console.min, panels.console.max, kConsoleFill);
        canvas.horizontalLine(0.0f, panels.console.max.x, panels.console.min.y - 1.0f, kPanelEdge, 2.0f);
        drawResources(canvas, resources);
        // Dark below the light text, so the line reads on grass and on water.
        const Vector2D noticeAt{panels.console.max.x * 0.5f, panels.console.min.y - 52.0f};
        canvas.hudText(noticeAt + Vector2D{2.0f, 2.0f}, {0, 0, 0, 220}, notice, UiCanvas::Align::Center, kNoticeTextSize);
        canvas.hudText(noticeAt, kWarning, notice, UiCanvas::Align::Center, kNoticeTextSize);

        // HUD ADJUST: last two numbers are the source and on-screen corner size of each png.
        drawPanelFrame(canvas, panels.minimap, text("hud.minimap"), canvas.textures().load(kBannerSlots), 64, 32.0f);
        drawPanelFrame(canvas, panels.status, text("hud.selection"), canvas.textures().load(kWoodTable), 128, 56.0f);
        drawPanelFrame(canvas, panels.command, text("hud.commands"), canvas.textures().load(kWoodSlots), 64, 32.0f);

        drawMinimapPanel(canvas, panels.minimap, minimap);
        if (selection.selectedCount > 1) {
            drawPortraitGrid(canvas, panels.status, selection);
        } else {
            drawSingleSelection(canvas, panels.status, selection, liveSprite);
        }
        drawCommandCard(canvas, panels.command, selection);
        if (idleWorkers > 0) {
            drawIdleWorkers(canvas, panels.idleWorkers, idleWorkers);
        }
        // Always over the command card, wherever the button is: clear of the notice and of the other buttons.
        if (m_tooltip) {
            drawTooltip(canvas, *m_tooltip, {panels.command.min.x, panels.console.min.y - 10.0f}, panels.command.width());
        }

        if (m_mouse.leftReleased) {
            m_heldId.clear();
        }
    }

    void HudOverlay::drawResources(UiCanvas& canvas, const core::render::UpdateHudResources& shown) const {
        const auto& resources = shown.resources;
        const bool showsRemains = shown.mostRemains > 0;
        const bool showsPacts = shown.pacts >= 0;
        // HUD ADJUST: top-right resource pills are positioned and spaced in this block.
        const Vector2D size{142.0f, 34.0f};
        constexpr float kTop = 12.0f, kGap = 12.0f;
        float x = std::max(canvas.size().x, 1280.0f) - kMargin - size.x * 4.0f - kGap * 3.0f -
                  (showsRemains || showsPacts ? size.x + kGap : 0.0f);
        const auto pill = [&](const std::string& label, const std::string& value, const UiColor color,
                              const core::data::SpriteClip* icon, const UiColor valueColor = kTextMain) {
            drawResourcePill(canvas, {{x, kTop}, {x + size.x, kTop + size.y}}, label, value, color, icon, valueColor);
            x += size.x + kGap;
        };

        const auto& registry = core::data::DataRegistry::global();
        // Population at/over capacity blocks new production: flag it red.
        const bool supplyCapped = resources.foodUsed >= resources.foodCapacity;
        core::data::SpriteClip sword;
        sword.texture = kSwords;
        sword.sourceW = 96;
        sword.sourceH = 128;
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
             registry.sprite("resource.meat"), supplyCapped ? kDanger : kTextMain);
        pill(text("hud.army"), formatNumber(resources.army), kPanelHigh, &sword);
    }

    void HudOverlay::drawIdleWorkers(UiCanvas& canvas, const Box& box, const int count) {
        const Button state = button("idle_workers", box);
        // HUD ADJUST: the button in the 128 px picture is 90 px wide and starts at (19, 17).
        const float scale = box.width() / 90.0f;
        const Vector2D artMin{box.min.x - 19.0f * scale, box.min.y - 17.0f * scale};
        canvas.image(canvas.textures().load(state.held ? kButtonPressed : kButtonRegular), artMin,
                     {artMin.x + 128.0f * scale, artMin.y + 128.0f * scale},
                     state.hovered ? kWhite : UiColor{225, 235, 240, 245});
        if (const auto* worker = core::data::DataRegistry::global().sprite(kIdleWorkerSprite)) {
            if (auto* texture = canvas.textures().load(worker->texture)) {
                const SourceRect frame{worker->sourceX, worker->sourceY, worker->sourceW, worker->sourceH};
                drawStanding(canvas, box.inset(9.0f), {texture, TextureStore::trim(*texture, frame)});
            }
        }
        // On the picture, so with a dark edge like the notice.
        const auto label = [&](const Vector2D& at, const UiColor color, const std::string& text,
                               const UiCanvas::Align align, const float size) {
            canvas.hudText(at + Vector2D{1.0f, 1.0f}, {0, 0, 0, 220}, text, align, size);
            canvas.hudText(at, color, text, align, size);
        };
        label({box.min.x + 6.0f, box.min.y + 3.0f}, kWarning, "F1", UiCanvas::Align::Left, UiCanvas::kHudTextSize);
        label({box.max.x - 7.0f, box.max.y - 25.0f}, kTextMain, std::to_string(count), UiCanvas::Align::Right, 20.0f);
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
        const Box grid{{status.min.x + 18.0f, status.min.y + 44.0f}, {status.max.x - 18.0f, status.max.y - 18.0f}};
        const int count = static_cast<int>(selection.portraits.size());
        if (count == 0) {
            return;
        }
        const int columns = count <= 6 ? 3 : (count <= 12 ? 4 : 6);
        const int rows = (count + columns - 1) / columns;
        constexpr float kGap = 4.0f;
        const float cell = std::floor(std::min({
            44.0f,
            (grid.width() - kGap * static_cast<float>(columns - 1)) / static_cast<float>(columns),
            (grid.height() - kGap * static_cast<float>(rows - 1)) / static_cast<float>(rows)}));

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
        // A whole army can be more than there are portraits.
        if (selection.selectedCount > count) {
            canvas.hudText({grid.min.x + static_cast<float>(columns) * (cell + kGap) + 6.0f,
                            grid.min.y + static_cast<float>(rows) * (cell + kGap) - 24.0f},
                           kTextMain, "+" + std::to_string(selection.selectedCount - count), UiCanvas::Align::Left, 18.0f);
        }
        // Buildings of one type train together. The list keeps clear of the widest grid.
        if (selection.kind == HudSelectionKind::Building) {
            drawProduction(canvas, status, {grid.min.x + 70.0f, status.min.y + 48.0f}, selection);
        }
    }

    void HudOverlay::drawSingleSelection(UiCanvas& canvas, const Box& status,
                                         const core::render::UpdateHudSelection& selection,
                                         const TextureRegion& liveSprite) {
        auto& textures = canvas.textures();
        const Box portrait{{status.min.x + 18.0f, status.min.y + 44.0f}, {status.min.x + 150.0f, status.max.y - 18.0f}};
        // Only one of the two pictures: they differ in size, so the lower one would look out behind the other.
        const bool live = selection.selectedCount == 1 && liveSprite.texture &&
                          liveSprite.source.w > 0 && liveSprite.source.h > 0;
        drawPortrait(canvas, portrait, live ? nullptr : selection.portraits.empty()
            ? textures.load(kAvatar) : portraitArt(textures, selection.portraits.front()));
        if (live) {
            drawLivePortrait(canvas, portrait, liveSprite);
        }
        if (selection.hasPrimaryUnit && selection.maxHp > 0.0f) {
            const float ratio = std::clamp(selection.hp / selection.maxHp, 0.0f, 1.0f);
            drawBar(canvas, {portrait.min.x, portrait.max.y + 6.0f}, {portrait.width(), 10.0f}, ratio, healthColor(ratio));
        }

        const Vector2D info{portrait.max.x + 24.0f, status.min.y + 48.0f};
        const auto line = [&](const float y, const UiColor color, const std::string& words) {
            canvas.hudText({info.x, info.y + y}, color, words);
        };
        if (!selection.hasPrimaryUnit) {
            line(0.0f, kTextDim, text("hud.nothing_selected"));
            return;
        }
        line(0.0f, kTextMain, selection.primaryName);
        const bool isResource = selection.kind == HudSelectionKind::Resource;
        line(28.0f, kTextDim, selection.action);
        line(isResource ? 28.0f : 56.0f, kTextMain, text(isResource ? "hud.remaining" : "hud.hp",
                                    {{"{hp}", formatRounded(selection.hp)}, {"{max}", formatRounded(selection.maxHp)}}) +
             (selection.maxMp > 0 ? "   " + text("hud.mp", {{"{mp}", std::to_string(selection.mp)},
                                                               {"{max}", std::to_string(selection.maxMp)}}) : ""));
        if (selection.hasCombatStats) {
            const float statsY = info.y + 86.0f;
            float x = info.x;
            if (selection.armed) {
                drawStatIcon(canvas, {x, statsY}, textures.load(kAttackIcon), kWarning);
                canvas.hudText({x + 24.0f, statsY + 2.0f}, kTextMain, formatRounded(selection.attackDamage) +
                               (selection.attackBonus > 0.0f ? " +" + formatRounded(selection.attackBonus) : ""));
                x += 78.0f;
            }
            drawStatIcon(canvas, {x, statsY}, textures.load(kArmorIcon), kMineral);
            canvas.hudText({x + 24.0f, statsY + 2.0f}, kTextMain, formatRounded(selection.armor));
            // Without a weapon it is how far the unit helps others.
            canvas.hudText({x + 78.0f, statsY + 2.0f}, kTextDim,
                           text("hud.range", {{"{range}", formatRounded(selection.attackRange)}}) +
                           (selection.groundOnly ? text("hud.ground_only") : ""));
        }

        // HUD ADJUST: under the numbers that this kind of selection has.
        const float aboutY = isResource ? 56.0f : selection.hasCombatStats ? 114.0f : 86.0f;
        line(aboutY, kTextMain, selection.about);
        const std::string strong = selection.strongAgainst.empty() ? std::string{}
            : text("hud.strong", {{"{units}", selection.strongAgainst}});
        const std::string weak = selection.weakAgainst.empty() ? std::string{}
            : text("hud.weak", {{"{units}", selection.weakAgainst}});
        // HUD ADJUST: a race has a dozen kinds, so the two lists get a column of their own. On a narrow
        // screen it is the corner over the numbers, with two lines for each.
        const float right = status.max.x - 24.0f;
        const bool wide = right - info.x > 700.0f;
        const float left = info.x + (wide ? 420.0f : 130.0f);
        const float half = wide ? 72.0f : 40.0f;
        canvas.hudParagraph({left, info.y}, {right, info.y + half}, kGas, strong);
        canvas.hudParagraph({left, info.y + half + 2.0f}, {right, info.y + 2.0f * half + 2.0f}, kWarning, weak);

        if (selection.kind == HudSelectionKind::Building) {
            drawProduction(canvas, status, info, selection);
        }
    }

    void HudOverlay::drawProduction(UiCanvas& canvas, const Box& status, const Vector2D& info,
                                    const core::render::UpdateHudSelection& selection) {
        constexpr float kCell = 32.0f;
        constexpr float kGap = 5.0f;
        constexpr int kMaxCells = 5;
        const float listWidth = kCell * kMaxCells + kGap * (kMaxCells - 1);
        const float listX = std::max(info.x + 230.0f, status.max.x - 18.0f - listWidth);
        const auto cellAt = [&](const int index, const float y) {
            const float x = listX + static_cast<float>(index) * (kCell + kGap);
            return Box{{x, y}, {x + kCell, y + kCell}};
        };
        const auto drawCell = [&](const Box& box, const std::string& iconKey, const bool locked,
                                  const bool hovered, const float progress) {
            canvas.fill(box.min, box.max, kPanelDark);
            if (const auto* clip = commandIcon(iconKey)) {
                drawSpriteClip(canvas, *clip, {{box.min.x + 3.0f, box.min.y + 3.0f}, {box.max.x - 3.0f, box.max.y - 7.0f}},
                               locked ? UiColor{140, 148, 150, 190} : kWhite);
            }
            canvas.fill({box.min.x + 2.0f, box.max.y - 5.0f},
                        {box.min.x + 2.0f + (kCell - 4.0f) * std::clamp(progress, 0.0f, 1.0f), box.max.y - 2.0f}, kWarning);
            canvas.frame(box.min, box.max, hovered ? kWhite : (locked ? kTextDim : kPanelEdge), hovered ? 2.0f : 1.0f);
        };

        if (!selection.trainOptions.empty() && selection.takesOrders) {
            const float producesY = info.y + 17.0f;
            canvas.hudText({listX, producesY - 17.0f}, kTextDim, text("hud.produces"));
            // What it only begins is in the command card and would not fit here.
            const auto here = std::ranges::count(selection.trainOptions, false,
                                                 &core::render::HudTrainOption::finishedElsewhere);
            const int options = std::min(static_cast<int>(here), kMaxCells);
            for (int i = 0; i < options; ++i) {
                const auto& option = selection.trainOptions[static_cast<std::size_t>(i)];
                const Box box = cellAt(i, producesY);
                const Button state = button("produce" + std::to_string(i), box);
                drawCell(box, option.iconKey, option.locked, state.hovered && !option.locked, 0.0f);
                if (state.hovered) {
                    m_tooltip = option.tooltip;
                }
                if (state.clicked) {
                    activate(trainButton(option));
                }
            }
        }
        if (!selection.trainQueue.empty()) {
            const float queueY = info.y + 77.0f;  // the bar below needs the rest of the panel
            canvas.hudText({listX, queueY - 17.0f}, kTextDim,
                           text("hud.queue", {{"{count}", std::to_string(selection.trainQueue.size())},
                                              {"{capacity}", std::to_string(selection.trainQueueCapacity)}}));
            const int queued = std::min(static_cast<int>(selection.trainQueue.size()), kMaxCells);
            for (int i = 0; i < queued; ++i) {
                const auto& item = selection.trainQueue[static_cast<std::size_t>(i)];
                drawCell(cellAt(i, queueY), item.iconKey, false, false, item.progress01);
            }
        }

        // Construction hides training: a building cannot do both.
        const Vector2D bar{listX, status.max.y - 24.0f};
        if (selection.underConstruction) {
            drawLabeledProgress(canvas, bar, {listWidth, 12.0f}, text("hud.constructing"), selection.buildProgress01, kGas);
        } else if (selection.trainQueueCount > 0) {
            drawLabeledProgress(canvas, bar, {listWidth, 12.0f},
                                selection.researching ? text("hud.researching", {{"{name}", selection.trainQueue.front().label}})
                                    : text("hud.training", {{"{count}", std::to_string(selection.trainQueueCount)}}),
                                selection.trainProgress01, kWarning);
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
                    commands = {move, stop, hold,
                                {text("command.gather"), "command.gather", "G", Kind::Action, Action::Gather},
                                {text("command.build"), "command.build", "B", Kind::OpenBuildMenu, Action::Build},
                                {text("command.repair"), "command.repair", "R", Kind::Action, Action::Repair},
                                attackMove};
                    // A race with more buildings than one page has room for keeps some apart.
                    if (std::ranges::contains(selection.buildOptions, true, &core::render::HudBuildOption::research)) {
                        commands.push_back({text("command.research_menu"), "command.research_menu", "", Kind::OpenResearchMenu});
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
        constexpr float kGap = 8.0f;
        const float gridTop = panel.min.y + 44.0f;
        const float cellW = (panel.width() - 28.0f - kGap * 2.0f) / 3.0f;
        const float cellH = (panel.max.y - gridTop - 16.0f - kGap * 2.0f) / 3.0f;
        TextureAsset* regular = canvas.textures().load(kButtonRegular);
        TextureAsset* pressed = canvas.textures().load(kButtonPressed);

        const auto commands = commandButtons(selection);
        for (std::size_t i = 0; i < commands.size(); ++i) {
            const auto& command = commands[i];
            const Vector2D min{panel.min.x + 14.0f + static_cast<float>(i % 3) * (cellW + kGap),
                               gridTop + static_cast<float>(i / 3) * (cellH + kGap)};
            const Box box{min, {min.x + cellW, min.y + cellH}};
            const Button state = button("command" + std::to_string(i), box);

            const UiColor tint = command.locked ? UiColor{120, 130, 134, 200}
                : state.hovered ? kWhite : UiColor{225, 235, 240, 245};
            // HUD ADJUST: the button in the 128 px picture is 90 x 94 px and starts at (19, 17).
            const Vector2D scale{cellW / 90.0f, cellH / 94.0f};
            const Vector2D artMin{min.x - 19.0f * scale.x, min.y - 17.0f * scale.y};
            canvas.image(state.held && !command.locked ? pressed : regular, artMin,
                         {artMin.x + 128.0f * scale.x, artMin.y + 128.0f * scale.y}, tint);
            if (const auto* clip = commandIcon(command.iconKey)) {
                // Above the name, which takes the lower 22 px.
                const float size = std::max(cellH - 26.0f, 16.0f);
                const Vector2D iconMin{min.x + (cellW - size) * 0.5f, box.max.y - 22.0f - size};
                drawSpriteClip(canvas, *clip, {iconMin, {iconMin.x + size, iconMin.y + size}},
                               command.locked ? UiColor{140, 148, 150, 200} : kWhite);
            }
            canvas.hudText({min.x + cellW * 0.5f, box.max.y - 21.0f}, command.locked ? kTextDim : kTextMain,
                           command.label, UiCanvas::Align::Center);
            canvas.hudText({min.x + 14.0f, min.y + 8.0f}, command.locked ? kTextDim : kWarning, command.hotkey);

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
