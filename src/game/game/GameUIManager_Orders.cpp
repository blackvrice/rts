// GameUIManager: orders that are armed by a key or a button and given with the left mouse button, and
// the worker's build submenu with its keys and the site of the chosen building.
#include "game/game/GameUIManager.hpp"

#include <memory>
#include <string>
#include <utility>

#include "core/command/LogicCommand.hpp"
#include "core/command/LogicCommandBus.hpp"
#include "core/data/DataRegistry.hpp"
#include "core/manager/CameraManager.hpp"
#include "core/model/Building.hpp"
#include "core/model/PlayerSlot.hpp"
#include "core/model/Unit.hpp"
#include "core/render/RenderCommand.hpp"
#include "core/render/RenderQueue.hpp"
#include "core/viewmodel/BuildingViewModel.hpp"
#include "core/world/GameWorld.hpp"
#include "game/game/OrderNotice.hpp"
#include "game/game/systems/ConstructionSystem.hpp"
#include "game/game/systems/GameplayQueries.hpp"

namespace rts::core::manager {
    bool GameUIManager::giveArmedOrder(const core::model::Vector2D& worldPos) {
        if (m_worldOrderMode == WorldOrderMode::Attack || !canOrder()) return false;
        bool keepsArmed = false;
        {
            const auto lock = m_world.acquireReadLock();
            // M sends what a building trains to its new rally point, and a gate calls its pacts.
            const bool buildingsToo = m_worldOrderMode == WorldOrderMode::Move || m_worldOrderMode == WorldOrderMode::Descend;
            if (selectedOwnUnits().empty() && (!buildingsToo || selectedOwnBuildings().empty())) {
                cancelArmedOrder();
                return false;
            }
            // An order for a site that is not free tells the player why. The next click tries another one.
            keepsArmed = m_worldOrderMode == WorldOrderMode::Build && !buildSiteAt(worldPos).free;
        }
        issueWorldOrderAtWorld(worldPos);
        if (keepsArmed) m_worldOrderMode = WorldOrderMode::Build;
        return true;
    }

    bool GameUIManager::cancelArmedOrder() {
        if (m_worldOrderMode == WorldOrderMode::Attack) return false;
        m_worldOrderMode = WorldOrderMode::Attack;
        return true;
    }

    void GameUIManager::openBuildMenu(const bool research) {
        if (!canOrder()) return;
        const auto lock = m_world.acquireReadLock();
        if (!queries::selectedBuilder(m_world, m_world.localPlayerId())) return;
        cancelArmedOrder();
        m_buildMenuOpen = true;
        m_buildMenuResearch = research;
    }

    bool GameUIManager::handleBuildKey(const core::model::Key key, const bool repeated) {
        using core::model::Key;
        if (key < Key::A || key > Key::Z) return false;
        if (!m_buildMenuOpen) {
            if (key != Key::B && key != Key::V) return false;
            // A key held down must not put the building away that the same key has just chosen.
            if (!repeated) openBuildMenu(key == Key::V);
            return true;
        }
        if (repeated) return true;
        const std::string letter(1, static_cast<char>('A' + (static_cast<int>(key) - static_cast<int>(Key::A))));
        const auto& registry = core::data::DataRegistry::global();
        core::type::TypeId chosen;
        {
            const auto lock = m_world.acquireReadLock();
            for (const auto building : queries::raceOf(m_world, m_world.localPlayerId()).buildings) {
                const auto& data = registry.buildingOrDefault(building);
                if (data.isResearch == m_buildMenuResearch && data.hotkey == letter) chosen = building;
            }
        }
        if (chosen.valid()) armBuildPlacement(chosen);
        return true;
    }

    void GameUIManager::armBuildPlacement(const core::type::TypeId building) {
        core::world::OrderRefusal refusal;
        {
            const auto lock = m_world.acquireReadLock();
            if (!queries::selectedBuilder(m_world, m_world.localPlayerId())) return;
            refusal = queries::buildRefusal(m_world, m_world.localPlayerId(), building);
        }
        if (refusal.refused()) {
            showNotice(refusalText(refusal), true);  // the submenu stays open to choose something else
            return;
        }
        m_pendingBuilding = building;
        m_worldOrderMode = WorldOrderMode::Build;
        m_buildMenuOpen = false;
    }

    GameUIManager::BuildSite GameUIManager::buildSiteAt(const core::model::Vector2D& worldPos) const {
        const auto& data = core::data::DataRegistry::global().buildingOrDefault(m_pendingBuilding);
        // The same question the order asks, so the color matches the answer.
        const auto [center, problem] = ConstructionSystem::placementAt(m_world, data, worldPos);
        const auto builder = queries::selectedBuilder(m_world, m_world.localPlayerId());
        return { center, problem == core::world::RefusalReason::None &&
                         (!builder || ConstructionSystem::canReachSite(m_world, *builder, center, data)) };
    }

    // A green (free) or red (blocked) footprint follows the cursor while a building is armed.
    void GameUIManager::renderBuildSite() {
        if (m_worldOrderMode != WorldOrderMode::Build) return;
        if (!queries::selectedBuilder(m_world, m_world.localPlayerId())) {
            cancelArmedOrder();  // the worker is gone, and the left button selects again
            return;
        }
        if (!m_hasMousePos) return;
        const auto& data = core::data::DataRegistry::global().buildingOrDefault(m_pendingBuilding);
        const auto& tf = m_world.gridTransform();
        const auto [center, placeable] = buildSiteAt(m_camera.screenToWorld(m_mousePos));

        const core::model::Vector2D half {
            static_cast<float>(data.footprintWidth) * tf.tileSize * 0.5f,
            static_cast<float>(data.footprintHeight) * tf.tileSize * 0.5f
        };
        const core::model::Vector2D topLeft { center.x - half.x, center.y - half.y };
        const core::model::Vector2D bottomRight { center.x + half.x, center.y + half.y };

        // The building as it will stand there. Its picture is larger than the ground it takes, so the
        // rectangle over it tells which tiles have to be free.
        const std::string key = "building." + std::string { m_pendingBuilding.str() } +
            (core::model::usesBlueSprites(m_world.localPlayerId()) ? ".blue" : ".red");
        if (const auto* clip = core::data::DataRegistry::global().sprite(key)) {
            auto picture = core::viewmodel::pictureOf(*clip, center);
            picture.opacity = placeable ? 0.65f : 0.35f;
            picture.role = core::render::SpriteRole::Other;  // it hides nobody
            m_renderQueue.emplace(core::render::RenderLayer::World, 49, std::move(picture));
        }

        m_renderQueue.emplace(
            core::render::RenderLayer::World,
            50,  // above world sprites so the ghost reads clearly
            core::render::DrawRect {
                .rect = core::model::Rect{ topLeft, bottomRight },
                .border_color = placeable ? 0x44EE44FFu : 0xEE2222FFu,
                .color        = placeable ? 0x44EE4440u : 0xEE222240u
            });
    }
}
