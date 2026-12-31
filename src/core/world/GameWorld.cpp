#include "core/world/GameWorld.hpp"

#include "core/manager/PathManager.hpp"
#include "core/map/TileMapSoA.hpp"
#include "core/model/IElement.hpp"
#include "core/model/IGameElement.hpp"
#include "core/model/Building.hpp"
#include "core/model/Flight.hpp"
#include "core/model/ResourceNode.hpp"
#include "core/model/Projectile.hpp"
#include "core/model/Unit.hpp"
#include "core/data/DataRegistry.hpp"
#include "core/world/GameWorldGridQuery.hpp"
#include "core/world/WorldRuntimeServices.hpp"

#include <axiontela/utility/Fnv1a.hpp>

#include <algorithm>
#include <cmath>

namespace rts::core::world {
    namespace {
        constexpr float kPathingAgentRadius = 28.0f;
        constexpr float kStructurePathClearancePadding = 16.0f;
    }

    GameWorld::GameWorld()
        : m_tileMap(std::make_unique<map::TileMapSoA>())
        , m_gridQuery(std::make_unique<GameWorldGridQuery>(*this))
        , m_pathManager(std::make_unique<manager::PathManager>())
        , m_gridTransform{64.f} {
        m_tileMap->init(32, 32);
        rebuildTerrainRegions();
        m_emptyFog.init(32, 32);
        m_playerResources.emplace(model::PlayerId::Local, model::PlayerResourceState {});
        m_playerResources.emplace(model::PlayerId::Enemy, model::PlayerResourceState {});
        // Default 1v1 (human vs AI) so a bare world behaves like before; a match
        // replaces this from its map/config in GameLogicManager::setupInitialWorld.
        setPlayers({
            model::PlayerSlot { model::TeamId::Player, model::TeamId::Player,
                                model::PlayerController::Human, model::PlayerColor::Blue, false },
            model::PlayerSlot { model::TeamId::Enemy, model::TeamId::Enemy,
                                model::PlayerController::Ai, model::PlayerColor::Red, false }
        }, model::TeamId::Player);
    }

    // The runtime services are kept by address. A later world at the same address would
    // take over the old spatial index and miss everything ordered before its first tick.
    GameWorld::~GameWorld() {
        resetRuntimeServices(*this);
    }

    GameWorld::ReadLock GameWorld::acquireReadLock() const {
        return ReadLock(m_mutex);
    }

    GameWorld::WriteLock GameWorld::acquireWriteLock() {
        return WriteLock(m_mutex);
    }

    void GameWorld::addElement(const std::shared_ptr<model::IElement>& element) {
        m_elements.push_back(element);

        // Game elements get an EntityId handle and a resolver so they can refer to
        // targets by id instead of raw pointers.
        if (auto gameElement = std::dynamic_pointer_cast<model::IGameElement>(element)) {
            const ecs::EntityId id = m_entities.create();
            gameElement->setEntityId(id);
            m_entityByIndex[id.index] = gameElement;
            attachGameElement(gameElement);
        }

        onCollisionChanged();
    }

    void GameWorld::restoreEntityState(ecs::EntityManager::State state) {
        m_entities.restore(std::move(state));
        m_entityByIndex.clear();
    }

    void GameWorld::restoreElement(const std::shared_ptr<model::IElement>& element, const ecs::EntityId id) {
        m_elements.push_back(element);
        if (auto gameElement = std::dynamic_pointer_cast<model::IGameElement>(element)) {
            gameElement->setEntityId(id);
            // Only handles the restored allocator still considers alive resolve;
            // dead elements stay in the list (hash/render) like in the live match.
            if (m_entities.isAlive(id)) {
                m_entityByIndex[id.index] = gameElement;
            }
            attachGameElement(gameElement);
        }
        onCollisionChanged();
    }

    void GameWorld::restoreProjectile(
        const model::Vector2D position, model::IGameElement* target,
        const model::Vector2D lastKnownTargetPosition, const data::MovementDomain targetLayer,
        const float angleDeg,
        const float damage, const int ownerTeam, const ecs::EntityId shooter, const float speed,
        const data::WeaponType weapon, const data::SplashRadii splash,
        const std::string& spriteKey, const model::Vector2D origin, const data::Blow& blow, const float fuseLeft) {
        model::Projectile::SplashApplier applySplash;
        if (splash.any()) {
            applySplash = [this](const model::Vector2D& center, float dmg,
                                 data::WeaponType wt, int team, ecs::EntityId from,
                                 data::SplashRadii radii, data::MovementDomain layer,
                                 const model::IGameElement* struck, const model::Vector2D& origin,
                                 const data::Blow& struckBy) {
                return applySplashDamage(center, dmg, wt, team, from, radii, layer, struck, origin, struckBy);
            };
        }
        auto projectile = std::make_shared<model::Projectile>(
            position, target, damage, ownerTeam, shooter, speed, weapon,
            splash, std::move(applySplash), spriteKey, blow);
        projectile->restoreFlight(lastKnownTargetPosition, angleDeg, targetLayer, origin);
        if (projectile->isBomb()) projectile->restoreFuse(fuseLeft);
        if (const auto from = resolve(shooter)) projectile->setLaunchLayer(from->movementDomain());
        m_projectiles.push_back(std::move(projectile));
    }

    void GameWorld::attachGameElement(const std::shared_ptr<model::IGameElement>& gameElement) {
        gameElement->setEntityResolver(
            [this](const ecs::EntityId target) -> model::IGameElement* {
                return resolve(target).get();
            });
        gameElement->setRelationQuery(
            [this](const int a, const int b) { return areEnemies(a, b); });
        gameElement->setProjectileSpawner(
            [this, shooter = gameElement->entityId()](
                   const model::Vector2D& origin, model::IGameElement* target,
                   float damage, data::WeaponType weapon, int team,
                   data::SplashRadii splash, const std::string& spriteKey, const data::Blow& blow) {
                spawnProjectile(origin, target, damage, weapon, team, shooter, splash, spriteKey, blow);
            });

        // Attackers and workers deal with the same footprint rectangle that blocks
        // movement, so every wall and corner counts alike.
        const auto setFootprint = [&](const int width, const int height) {
            const float tile = m_gridTransform.tileSize > 0.f ? m_gridTransform.tileSize : 32.f;
            const sim::Fixed halfTile = sim::Fixed::fromFloat(tile) / sim::Fixed::fromInt(2);
            gameElement->setBodyHalfExtents({ halfTile * sim::Fixed::fromInt(width),
                                              halfTile * sim::Fixed::fromInt(height) });
        };
        const auto& registry = data::DataRegistry::global();
        if (const auto building = std::dynamic_pointer_cast<model::Building>(gameElement)) {
            const auto& d = registry.buildingOrDefault(building->typeId());
            setFootprint(d.footprintWidth, d.footprintHeight);
        } else if (const auto node = std::dynamic_pointer_cast<model::ResourceNode>(gameElement)) {
            const auto& d = registry.resource(node->type());
            setFootprint(d.footprintWidth, d.footprintHeight);
        }
    }

    void GameWorld::resetForNewMatch() {
        m_elements.clear();
        m_projectiles.clear();
        m_projectilePool.clear();
        m_remains.clear();
        m_nextRemainsId = 1;
        m_pacts.clear();
        m_research.clear();
        m_zones.clear();
        m_entities = ecs::EntityManager{};
        m_entityByIndex.clear();
        m_currentTick = 0;
        m_gameResult = GameResult::InProgress;
        m_record = {};
        onCollisionChanged();
    }

    void GameWorld::spawnProjectile(const std::shared_ptr<model::Projectile>& projectile) {
        if (projectile) {
            m_projectiles.push_back(projectile);
        }
    }

    void GameWorld::spawnProjectile(model::Vector2D origin, model::IGameElement* target,
                                    float damage, data::WeaponType weapon, int ownerTeam,
                                    const ecs::EntityId shooter,
                                    data::SplashRadii splash, const std::string& spriteKey,
                                    const data::Blow& blow) {
        constexpr float kProjectileSpeed = 520.0f;
        model::Projectile::SplashApplier applySplash;
        if (splash.any()) {
            applySplash = [this](const model::Vector2D& center, float dmg,
                                 data::WeaponType wt, int team, ecs::EntityId from,
                                 data::SplashRadii radii, data::MovementDomain layer,
                                 const model::IGameElement* struck, const model::Vector2D& origin,
                                 const data::Blow& struckBy) {
                return applySplashDamage(center, dmg, wt, team, from, radii, layer, struck, origin, struckBy);
            };
        }

        std::shared_ptr<model::Projectile> projectile;
        if (!m_projectilePool.empty()) {
            projectile = std::move(m_projectilePool.back());
            m_projectilePool.pop_back();
            projectile->reset(origin, target, damage, ownerTeam, shooter, kProjectileSpeed,
                              weapon, splash, std::move(applySplash), spriteKey, blow);
        } else {
            projectile = std::make_shared<model::Projectile>(
                origin, target, damage, ownerTeam, shooter, kProjectileSpeed, weapon,
                splash, std::move(applySplash), spriteKey, blow);
        }

        if (const auto from = resolve(shooter)) projectile->setLaunchLayer(from->movementDomain());

        m_projectiles.push_back(projectile);
        emitSound(*this, SoundCue::AttackFire, origin, 52.0f);
        // The flash belongs to bolts of magic: an arrow or a spear leaves the hand without fire.
        if (!data::DataRegistry::global().sprite(spriteKey)) {
            emitEffect(*this, EffectType::AttackFlash,
                       model::liftedTo(projectile->launchLayer(), origin), 28.0f, 0.22f);
        }
    }

    const std::vector<std::shared_ptr<model::Projectile>>& GameWorld::projectiles() const {
        return m_projectiles;
    }

    void GameWorld::updateProjectiles(const float dt) {
        for (const auto& projectile : m_projectiles) {
            const bool wasExpired = projectile->expired();
            projectile->tick(dt);
            if (!wasExpired && projectile->expired()) {
                if (projectile->bloodDrawn() > sim::Fixed {}) {
                    if (const auto shooter = std::dynamic_pointer_cast<model::Unit>(resolve(projectile->shooter()))) {
                        shooter->drinkFrom(projectile->bloodDrawn());
                    }
                }
                const auto impact = projectile->position();
                emitSound(*this, SoundCue::Hit, impact, 58.0f);
                emitEffect(*this, EffectType::HitSpark,
                           model::liftedTo(projectile->targetLayer(), impact), 40.0f, 0.35f);
                // Only siege shots scorch the ground; arrows/normal hits leave no
                // lingering decal.
                if (projectile->weaponType() == data::WeaponType::Siege &&
                    projectile->targetLayer() == data::MovementDomain::Ground) {
                    emitEffect(*this, EffectType::ScorchDecal, impact, 26.0f, 7.0f, 0x24160D66u);
                }
            }
        }
        auto it = m_projectiles.begin();
        while (it != m_projectiles.end()) {
            if ((*it)->expired()) {
                if (m_projectilePool.size() < 128) {
                    m_projectilePool.push_back(std::move(*it));
                }
                it = m_projectiles.erase(it);
            } else {
                ++it;
            }
        }
    }

    namespace {
        // HP of one that others can drink from; 0 for everybody else.
        sim::Fixed bloodOf(const model::IGameElement& element) {
            const auto* unit = dynamic_cast<const model::Unit*>(&element);
            return unit && unit->isFighter() ? sim::Fixed::fromFloat(unit->getHp()) : sim::Fixed {};
        }
    }

    sim::Fixed GameWorld::applySplashDamage(const model::Vector2D& center, const float damage,
                                      const data::WeaponType weapon, const int ownerTeam,
                                      const ecs::EntityId shooter,
                                      const data::SplashRadii& splash,
                                      const data::MovementDomain layer,
                                      const model::IGameElement* struck, const model::Vector2D& origin,
                                      const data::Blow& blow) {
        if (splash.sharesTheHit()) {
            return shareHit(center, damage, weapon, ownerTeam, shooter, splash, layer, struck, origin, blow);
        }
        sim::Fixed drawn;
        for (const auto& element : m_elements) {
            auto victim = std::dynamic_pointer_cast<model::IGameElement>(element);
            if (!victim || victim->getAction() == model::ActionType::Dead ||
                victim->movementDomain() != layer) {
                continue;
            }
            // No friendly/allied fire and no collateral on neutral objects (resources).
            if (!areEnemies(ownerTeam, victim->getTeamId())) {
                continue;
            }
            const model::Vector2D pos = victim->getPosition();
            const float dx = pos.x - center.x;
            const float dy = pos.y - center.y;
            const float dist = std::sqrt(dx * dx + dy * dy);
            const float falloff = data::splashFalloff(dist, splash);
            if (falloff <= 0.0f) {
                continue;
            }
            const auto before = bloodOf(*victim);
            victim->sufferDamage(
                damage * falloff * data::damageMultiplier(weapon, victim->armorType()),
                nullptr, { .shot = weapon != data::WeaponType::Siege });
            drawn += before - bloodOf(*victim);
            victim->noticeShot(shooter);
        }
        return drawn;
    }

    sim::Fixed GameWorld::shareHit(const model::Vector2D& center, const float damage, const data::WeaponType weapon,
                             const int ownerTeam, const ecs::EntityId shooter, const data::SplashRadii& splash,
                             const data::MovementDomain layer, const model::IGameElement* struck,
                             const model::Vector2D& origin, const data::Blow& blow) {
        const auto* kind = data::DataRegistry::global().unit(blow.kind);
        const auto fixed = [](const model::Vector2D& p) {
            return sim::FixedVec2 { sim::Fixed::fromFloat(p.x), sim::Fixed::fromFloat(p.y) };
        };
        const auto flown = fixed(center) - fixed(origin);
        const auto length = flown.length();
        // Whether the place lies in the strip behind the target.
        const auto isBehind = [&](const sim::FixedVec2& place) {
            if (length.raw() == 0) return false;
            const auto way = place - fixed(center);
            const auto along = [&](const sim::Fixed x, const sim::Fixed y) {
                return (std::int64_t { way.x.raw() } * x.raw() + std::int64_t { way.y.raw() } * y.raw()) / length.raw();
            };
            const auto aside = along(-flown.y, flown.x);
            const auto half = sim::Fixed::fromFloat(splash.width * 0.5f).raw();
            return along(flown.x, flown.y) >= 0 && aside <= half && -aside <= half;
        };
        struct Other { sim::Fixed distance; std::uint32_t index; std::shared_ptr<model::IGameElement> element; };
        std::vector<Other> others;
        for (const auto& element : m_elements) {
            auto other = std::dynamic_pointer_cast<model::IGameElement>(element);
            if (!other || other.get() == struck || other->getAction() == model::ActionType::Dead ||
                other->movementDomain() != layer || !areEnemies(ownerTeam, other->getTeamId())) {
                continue;
            }
            const auto nearest = sim::clampToRect(fixed(center), fixed(other->getPosition()), other->bodyHalfExtents());
            const auto distance = (nearest - fixed(center)).length();
            if (distance <= sim::Fixed::fromFloat(splash.outer) && (splash.width <= 0.0f || isBehind(nearest))) {
                others.push_back({ distance, other->entityId().index, std::move(other) });
            }
        }
        std::ranges::sort(others, {}, [](const Other& other) { return std::pair { other.distance, other.index }; });
        if (splash.maxOthers > 0 && others.size() > static_cast<std::size_t>(splash.maxOthers)) {
            others.resize(static_cast<std::size_t>(splash.maxOthers));
        }
        sim::Fixed drawn;
        for (const auto& other : others) {
            const auto before = bloodOf(*other.element);
            const bool building = dynamic_cast<const model::Building*>(other.element.get()) != nullptr;
            const float share = splash.share * (building ? splash.buildingShare : 1.0f);
            other.element->sufferDamage(
                damage * share * data::damageMultiplier(weapon, other.element->armorType()), nullptr,
                { .shot = weapon != data::WeaponType::Siege });
            drawn += before - bloodOf(*other.element);
            other.element->noticeShot(shooter);
            // Fire spreads to all it touches.
            if (auto* unit = kind && kind->burn.any() ? dynamic_cast<model::Unit*>(other.element.get()) : nullptr) {
                unit->burn(kind->burn);
            }
        }
        return drawn;
    }

    void GameWorld::initTileMap(const int width, const int height, const float tileSize) {
        m_tileMap->init(width, height);
        m_emptyFog.init(width, height);
        for (auto& [id, fog] : m_fogs) {
            fog.init(width, height);
        }
        m_gridTransform.tileSize = tileSize;
        m_scenery = {};
        m_levels.clear();
        rebuildTerrainRegions();
        onCollisionChanged();
    }

    void GameWorld::setPlayers(std::vector<model::PlayerSlot> players, const int localPlayerId) {
        m_players = std::move(players);
        // Slot order is iteration order everywhere (economy, AI, hash), so keep it
        // sorted by id regardless of how the caller listed them.
        std::sort(m_players.begin(), m_players.end(),
                  [](const auto& a, const auto& b) { return a.id < b.id; });
        m_localPlayerId = localPlayerId;
        const auto& registry = data::DataRegistry::global();
        m_remainsMatter = std::ranges::any_of(m_players, [&](const model::PlayerSlot& slot) {
            return registry.usesRemains(registry.raceOrDefault(slot.race));
        });
        m_fogs.clear();
        for (const auto& slot : m_players) {
            m_fogs[slot.id].init(gridWidth(), gridHeight());
        }
    }

    const model::PlayerSlot* GameWorld::player(const int playerId) const {
        for (const auto& slot : m_players) {
            if (slot.id == playerId) return &slot;
        }
        return nullptr;
    }

    model::PlayerSlot* GameWorld::player(const int playerId) {
        for (auto& slot : m_players) {
            if (slot.id == playerId) return &slot;
        }
        return nullptr;
    }

    bool GameWorld::areEnemies(const int a, const int b) const {
        if (a == model::TeamId::Neutral || b == model::TeamId::Neutral || a == b) {
            return false;
        }
        const auto* slotA = player(a);
        const auto* slotB = player(b);
        const int allianceA = slotA ? slotA->alliance : a;
        const int allianceB = slotB ? slotB->alliance : b;
        return allianceA != allianceB;
    }

    bool GameWorld::areAllies(const int a, const int b) const {
        if (a == model::TeamId::Neutral || b == model::TeamId::Neutral) {
            return false;
        }
        return a == b || !areEnemies(a, b);
    }

    bool GameWorld::isAiControlled(const int playerId) const {
        const auto* slot = player(playerId);
        return slot && slot->controller == model::PlayerController::Ai;
    }

    const map::FogOfWar& GameWorld::fog(const int playerId) const {
        const auto it = m_fogs.find(playerId);
        return it != m_fogs.end() ? it->second : m_emptyFog;
    }

    void GameWorld::updateFog() {
        // Demote last tick's Visible cells to Explored, then re-reveal every
        // player's fog from the live units/buildings of that player and its allies
        // (shared alliance vision). Resources grant no vision; enemy elements never
        // reveal for you.
        for (auto& [id, fog] : m_fogs) {
            fog.resetVisible();
        }
        m_visionSources.clear();
        const float tileSize = m_gridTransform.tileSize > 0.f ? m_gridTransform.tileSize : 1.f;
        // sightRange is authored as a tile count, but vision should reveal at the
        // on-screen tile scale the art/grass grid is drawn at (kVisualTilePixels),
        // not the finer internal pathfinding tile (tileSize) used for collision and
        // routing. Otherwise a unit's vision is a fraction of the tiles the player
        // visually sees around it. The fog grid stays at tileSize resolution.
        constexpr float kVisualTilePixels = 64.0f;
        for (const auto& element : m_elements) {
            const auto ge = std::dynamic_pointer_cast<model::IGameElement>(element);
            if (!ge || ge->getTeamId() == model::TeamId::Neutral ||
                ge->getAction() == model::ActionType::Dead) {
                continue;
            }
            const int owner = ge->getTeamId();
            bool looksUp = m_levels.empty() || levelAt(ge->getPosition()) != map::Level::Low;
            float worldRange = 0.f;  // vision radius in world pixels
            if (const auto unit = std::dynamic_pointer_cast<model::Unit>(element)) {
                worldRange = std::max(0.0f, unit->getSightRange()) * kVisualTilePixels;
                looksUp = looksUp || unit->isFlying();
            } else if (const auto building = std::dynamic_pointer_cast<model::Building>(element)) {
                const auto& d = data::DataRegistry::global().buildingOrDefault(building->typeId());
                worldRange = d.sightRange > 0.f
                    ? d.sightRange * kVisualTilePixels
                    : static_cast<float>(std::max(d.footprintWidth, d.footprintHeight) + 3) * tileSize;
            } else {
                continue;
            }
            const auto cell = m_gridTransform.worldToGrid(ge->getPosition());
            const int radiusTiles = static_cast<int>(std::ceil(worldRange / tileSize));
            if (const auto unit = std::dynamic_pointer_cast<model::Unit>(element);
                unit && !unit->reveals().empty()) {
                // Just the ground it stands on: what is around it stays in the dark.
                const int spot = static_cast<int>(std::ceil(kVisualTilePixels / tileSize));
                const auto isShownTo = [&](const int playerId) {
                    return std::ranges::any_of(unit->reveals(), [&](const auto& reveal) { return areAllies(reveal.team, playerId); });
                };
                for (auto& [playerId, fog] : m_fogs) {
                    if (isShownTo(playerId)) fog.revealCircle(cell.x, cell.y, spot);
                }
                if (isShownTo(m_localPlayerId)) {
                    m_visionSources.push_back({ ge->getPosition(), kVisualTilePixels, true });
                }
            }
            for (auto& [playerId, fog] : m_fogs) {
                if (!areAllies(owner, playerId)) continue;
                if (looksUp) fog.revealCircle(cell.x, cell.y, radiusTiles);
                else fog.revealLowInCircle(cell.x, cell.y, radiusTiles, m_levels);
            }
            // Exact world-space circle for the renderer's smooth reveal (the tile
            // grid above is intentionally coarser for gameplay/explored memory).
            if (areAllies(owner, m_localPlayerId)) {
                m_visionSources.push_back({ ge->getPosition(), worldRange, looksUp });
            }
        }
    }

    std::uint64_t GameWorld::worldHash() const {
        // FNV-1a over quantized, render-independent state. Floats are rounded so
        // visually-identical states hash identically.
        std::uint64_t h = axiontela::kFnv1a64Offset;
        // Mixes whole 64-bit words, so axiontela::Fnv1a64 (byte-wise) is not a drop-in:
        // it would change every recorded hash.
        const auto mix = [&h](const std::uint64_t v) {
            h ^= v;
            h *= axiontela::kFnv1a64Prime;
        };
        const auto mixF = [&mix](const float f) {
            mix(static_cast<std::uint64_t>(std::llround(f)));
        };
        const auto mixSigned = [&mix](const int v) {
            mix(static_cast<std::uint64_t>(static_cast<std::int64_t>(v)));
        };
        const auto mixBool = [&mix](const bool v) {
            mix(v ? 1ull : 0ull);
        };
        const auto mixEntityId = [&mix](const ecs::EntityId id) {
            mix((static_cast<std::uint64_t>(id.index) << 32) ^ id.generation);
        };
        const auto mixVec = [&mixF](const model::Vector2D& v) {
            mixF(v.x);
            mixF(v.y);
        };
        const auto mixOrder = [&](const model::UnitOrder& order) {
            mixSigned(static_cast<int>(order.type));
            mixEntityId(order.targetEntityId);
            mixVec(order.targetPosition);
            mixSigned(order.abilityId);
            mixSigned(order.buildingTypeId);
        };

        // 타입 식별자는 enum 인덱스가 아니라 **문자열 id 의 안정 해시**를 먹인다.
        // enum 순서를 바꾸면 해시가 바뀌던 것을 없앤다. docs/03-DETERMINISM.md H2
        //
        // 엔티티와 생산 대기열은 TypeId 를 직접 말한다. 집결지의 자원처럼 아직 enum 인
        // 값만 레지스트리를 거친다.
        const auto& typeRegistry = ::rts::core::data::DataRegistry::global();
        const auto mixTypeId = [&mix](const ::rts::core::type::TypeId id) {
            mix(id.stableHash());
        };
        const auto mixTypeOf = [&mix, &typeRegistry](const auto enumValue) {
            mix(typeRegistry.typeIdFor(enumValue).stableHash());
        };

        mix(static_cast<std::uint64_t>(m_currentTick));

        // Player slots (alliances/controllers decide who fights whom) and every
        // player's economy, in slot-id order.
        mixSigned(m_localPlayerId);
        for (const auto& slot : m_players) {
            const int team = slot.id;
            const auto& r = playerResources(team);
            mix(static_cast<std::uint64_t>(team));
            mixSigned(slot.alliance);
            mixSigned(static_cast<int>(slot.controller));
            mixBool(slot.eliminated);
            // The race decides what the player can build. The first one is left out, so matches
            // from before there were races keep their hashes.
            if (const auto race = typeRegistry.raceOrDefault(slot.race).typeId;
                race != typeRegistry.races().front().typeId) {
                mixTypeId(race);
            }
            mix(static_cast<std::uint64_t>(static_cast<std::int64_t>(r.gold)));
            mix(static_cast<std::uint64_t>(static_cast<std::int64_t>(r.mana)));
            mix(static_cast<std::uint64_t>(static_cast<std::int64_t>(r.foodUsed)));
            mix(static_cast<std::uint64_t>(static_cast<std::int64_t>(r.foodCapacity)));
            mix(static_cast<std::uint64_t>(static_cast<std::int64_t>(r.army)));
            // Only what the undead bring, so matches without them keep the hash they had.
            if (r.remains != 0 || r.remainsTicks != 0) {
                mixSigned(r.remains);
                mixSigned(r.remainsTicks);
            }
            // The same for the demons.
            if (const auto& p = pacts(team); p.any()) {
                mix(static_cast<std::uint64_t>(p.waiting.size()));
                for (const auto kind : p.waiting) mixTypeId(kind);
                mix(static_cast<std::uint64_t>(p.coming.size()));
                for (const auto kind : p.coming) mixTypeId(kind);
                mixBool(p.held);
                mixSigned(p.throneTicks);
                mixEntityId(p.gate);
                mixVec(p.spot);
                mixSigned(p.omenTicks);
                mixSigned(p.gateRest);
            }
            if (const auto& done = research(team).done; !done.empty()) {
                mix(static_cast<std::uint64_t>(done.size()));
                for (const auto step : done) mixTypeId(step);
            }
        }
        if (m_nextRemainsId != 1) {
            mix(m_nextRemainsId);
            for (const auto& one : m_remains) {
                mix(one.id);
                mixVec(one.position);
                mixSigned(one.ticksLeft);
            }
        }

        for (const auto& zone : m_zones) {
            mixTypeId(zone.ability);
            mixSigned(zone.team);
            mixEntityId(resolve(zone.caster) ? zone.caster : ecs::InvalidEntityId);  // a save forgets the dead
            mixVec(zone.spot);
            mixSigned(zone.ticksLeft);
            mixF(zone.radius);
        }

        // Entities in a stable order (by EntityId slot) so iteration order can't
        // perturb the hash.
        std::vector<model::IGameElement*> ents;
        ents.reserve(m_elements.size());
        for (const auto& el : m_elements) {
            if (auto* ge = dynamic_cast<model::IGameElement*>(el.get())) {
                ents.push_back(ge);
            }
        }
        std::sort(ents.begin(), ents.end(), [](const auto* a, const auto* b) {
            if (a->entityId().index != b->entityId().index) {
                return a->entityId().index < b->entityId().index;
            }
            return a->entityId().generation < b->entityId().generation;
        });

        for (auto* ge : ents) {
            const auto id = ge->entityId();
            mixEntityId(id);
            std::uint64_t tag = 0;
            float hp = 0.0f;
            const auto* unit = dynamic_cast<const model::Unit*>(ge);
            const auto* building = dynamic_cast<const model::Building*>(ge);
            const auto* resource = dynamic_cast<const model::ResourceNode*>(ge);
            if (unit) { tag = 1; hp = unit->getHp(); }
            else if (building) { tag = 2; hp = building->getHp(); }
            else if (resource) { tag = 3; hp = static_cast<float>(resource->remaining()); }
            mix(tag);
            const auto p = ge->getPosition();
            mixVec(p);
            mixF(hp);
            mixSigned(static_cast<int>(ge->getAction()));
            mixSigned(ge->getTeamId());

            if (unit) {
                const auto state = unit->runtimeState();
                mixTypeId(unit->typeId());
                mixSigned(static_cast<int>(state.action));
                mixSigned(static_cast<int>(state.animationAction));
                mixVec(state.moveTarget);
                mixVec(state.finalTargetWorld);
                mixVec(state.attackMoveTarget);
                mixVec(state.patrolStart);
                mixVec(state.patrolEnd);
                mixVec(state.patrolDestination);
                mixEntityId(state.attackTargetId);
                mixEntityId(state.buildTargetId);
                mixBool(state.attackMoveActive);
                mixBool(state.patrolActive);
                mixBool(state.patrolHeadingToEnd);
                mixBool(state.attackRetargetRequested);
                mix(static_cast<std::uint64_t>(state.orderQueue.size()));
                for (const auto& order : state.orderQueue) {
                    mixOrder(order);
                }
                mixTypeOf(state.carryingType);
                mixSigned(state.carryingAmount);
                mixSigned(state.maxCarryAmount);
                mixF(state.gatherProgressSeconds);
                mixSigned(static_cast<int>(state.gatherPhase));
                mixBool(state.deliveryReady);
                if (state.workedTicks != 0) mixSigned(state.workedTicks);
                mixEntityId(state.targetResourceId);
                mixEntityId(state.targetDropOffId);
                mixSigned(static_cast<int>(state.attackPhase));
                mixF(state.attackTimer);
                mixSigned(state.progressAnchor.x.raw());
                mixSigned(state.progressAnchor.y.raw());
                mixSigned(state.blockedTicks);
                mixSigned(state.lingerAnchor.x.raw());
                mixSigned(state.lingerAnchor.y.raw());
                mixSigned(state.lingerTicks);
                mixBool(state.aside.has_value());
                if (state.aside) {
                    mixSigned(state.aside->post.x.raw());
                    mixSigned(state.aside->post.y.raw());
                    mixSigned(state.aside->ticks);
                }
                mix(static_cast<std::uint64_t>(state.gridPath.size()));
                for (const auto& cell : state.gridPath) {
                    mixSigned(cell.x);
                    mixSigned(cell.y);
                }
                mixBool(state.conversion.has_value());
                if (state.conversion) {
                    mixTypeId(state.conversion->target);
                    mixEntityId(state.conversion->building);
                    mixF(state.conversion->progress);
                    mixBool(state.conversion->training);
                }
                const auto& skills = state.skills;
                for (const int value : { skills.stillTicks, skills.cooldownTicks,
                                         skills.lastSpot.x.raw(), skills.lastSpot.y.raw(),
                                         skills.runFrom.x.raw(), skills.runFrom.y.raw(), skills.run.raw(),
                                         skills.facing.x.raw(), skills.facing.y.raw(),
                                         skills.calmTicks, skills.recoveryTicks }) {
                    mixSigned(value);
                }
                mix(static_cast<std::uint64_t>(skills.reveals.size()));
                for (const auto& reveal : skills.reveals) {
                    mixSigned(reveal.team);
                    mixSigned(reveal.ticks);
                }
                mixEntityId(skills.struckBuilding);
                const auto& suffers = state.afflictions;
                mix(static_cast<std::uint64_t>(suffers.marks.size()));
                for (const auto& mark : suffers.marks) {
                    mixSigned(mark.team);
                    mixTypeId(mark.huntsAs);
                    mixSigned(mark.ticks);
                }
                for (const int value : { suffers.poisonTicks, suffers.poisonBeat, suffers.slowTicks, suffers.stunTicks }) {
                    mixSigned(value);
                }
                mixF(suffers.poisonPerSecond);
                mixF(suffers.slowShare * 100.0f);
                // Only what the fairies and spirits bring, so the others keep the hash they had.
                if (skills.hits != 0 || skills.hasteTicks != 0) {
                    mixSigned(skills.hits);
                    mixSigned(skills.hasteTicks);
                }
                for (const auto& light : suffers.lights) {
                    mixSigned(light.team);
                    mixSigned(light.ticks);
                }
                if (suffers.cutTicks != 0) {
                    mixSigned(suffers.cutTicks);
                    mixF(suffers.cutShare * 100.0f);
                }
                if (state.reshapeRest != 0) mixSigned(state.reshapeRest);
                // The same for what the dwarves bring.
                if (suffers.burnTicks != 0) {
                    mixSigned(suffers.burnTicks);
                    mixSigned(suffers.burnBeat);
                    mixF(suffers.burnPerSecond);
                }
                if (skills.settling) mixBool(true);
                if (skills.foldTicks != 0) mixSigned(skills.foldTicks);
                if (skills.healTicks != 0) mixSigned(skills.healTicks);
                if (skills.repairedHp != 0) mixSigned(skills.repairedHp);
                if (const auto& grave = state.grave; grave.remains != 0 || grave.claim != 0 || grave.ticksLeft != 0) {
                    mixSigned(grave.remains);
                    mix(grave.claim);
                    mixEntityId(grave.summoner);
                    mixSigned(grave.ticksLeft);
                }
                if (const auto& arrival = state.arrival; arrival.any()) {
                    mixSigned(arrival.ticksLeft);
                    mixSigned(arrival.omenTicks);
                    mixVec(arrival.spot);
                    mixBool(arrival.fresh);
                    mixF(arrival.dashLeft);
                }
                // Only units with an ability have MP, and most have no effect on them.
                if (const auto& cast = state.cast; cast.any()) {
                    mixSigned(cast.mpParts);
                    mixSigned(cast.restTicks);
                    mixBool(cast.runsItself);
                    mixSigned(cast.windupTicks);
                    if (cast.windupTicks > 0) {
                        mixVec(cast.spot);
                        mixEntityId(resolve(cast.target) ? cast.target : ecs::InvalidEntityId);
                        mixBool(cast.byItself);
                    }
                }
                for (const auto& effect : state.effects) {
                    mixTypeId(effect.ability);
                    mixSigned(effect.ticks);
                    mixF(effect.shield);
                    mixSigned(effect.idle);
                }
                if (state.reshaping) {
                    mixTypeId(state.reshaping->target);
                    mixEntityId(state.reshaping->partner);
                    mixSigned(state.reshaping->ticksLeft);
                }
            } else if (building) {
                const auto state = building->runtimeState();
                mixTypeId(building->typeId());
                mixBool(state.completed);
                mix(static_cast<std::uint64_t>(state.trainQueue.size()));
                for (const auto unitId : state.trainQueue) {
                    mixTypeId(unitId);
                }
                mixF(state.trainTimer);
                mixVec(state.rally ? state.rally->point : model::Vector2D {});
                mixBool(state.rally.has_value());
                // Only when there is one: matches without it keep the hash they always had.
                if (state.rally && state.rally->gather) {
                    mixTypeOf(*state.rally->gather);
                }
                mixF(state.buildTime);
                mixF(state.buildProgress);
                if (state.autoRepair) mixBool(true);
                if (state.hurried) mixSigned(2);
                if (const auto& m = state.mend; m != model::Building::Mend {}) {
                    for (const int value : { m.calmTicks, m.beat, m.work, m.paidHp, m.restTicks }) mixSigned(value);
                }
            } else if (resource) {
                mixTypeId(resource->typeId());
                mixSigned(resource->totalAmount());
                mixSigned(resource->remaining());
                mixSigned(resource->gatherAmountPerTrip());
                mixF(resource->gatherDurationSeconds());
                mixSigned(resource->maxGatherers());
                mixSigned(resource->reservedGathererCount());
            }
        }

        // Projectile order is spawn order, which is part of the deterministic
        // simulation stream. Include in-flight shots so replay checks catch ranged
        // fire-point, travel, and impact divergence before HP changes land.
        std::vector<const model::Projectile*> activeProjectiles;
        activeProjectiles.reserve(m_projectiles.size());
        for (const auto& projectile : m_projectiles) {
            if (projectile && !projectile->expired()) {
                activeProjectiles.push_back(projectile.get());
            }
        }
        mix(static_cast<std::uint64_t>(activeProjectiles.size()));
        for (const auto* projectile : activeProjectiles) {
            mixVec(projectile->position());
            mixVec(projectile->origin());  // decides what a shield takes off and who is hit behind the target
            mixVec(projectile->lastKnownTargetPosition());
            mixF(projectile->damage());
            mixF(projectile->speed());
            mixSigned(projectile->ownerTeamId());
            mixEntityId(projectile->shooter());
            mixTypeId(projectile->blow().kind);
            mixBool(projectile->blow().special);
            mixSigned(static_cast<int>(projectile->weaponType()));
            const auto splash = projectile->splash();
            mixF(splash.inner);
            mixF(splash.mid);
            mixF(splash.outer);
            if (splash.sharesTheHit()) {
                mixF(splash.share * 100.0f);
                mixSigned(splash.maxOthers);
                mixF(splash.buildingShare * 100.0f);
                if (splash.width > 0.0f) mixF(splash.width);
            }
            mixEntityId(projectile->target() ? projectile->target()->entityId() : ecs::InvalidEntityId);
            if (projectile->isBomb()) mixF(projectile->fuseLeft());
            // Only shots at flyers, so matches without any keep the hash they always had.
            if (projectile->targetLayer() == data::MovementDomain::Air) {
                mixSigned(static_cast<int>(projectile->targetLayer()));
            }
        }
        return h;
    }

    void GameWorld::setTileBlocked(const int x, const int y, const bool blocked) {
        if (x < 0 || y < 0 || x >= gridWidth() || y >= gridHeight()) {
            return;
        }
        m_tileMap->setMoveCost(x, y, blocked ? 0 : 1);
        rebuildTerrainRegions();
        onCollisionChanged();
    }

    void GameWorld::blockTiles(const std::vector<path::GridPos>& tiles) {
        for (const auto& tile : tiles) {
            if (tile.x >= 0 && tile.y >= 0 && tile.x < gridWidth() && tile.y < gridHeight()) {
                m_tileMap->setMoveCost(tile.x, tile.y, 0);
            }
        }
        rebuildTerrainRegions();
        onCollisionChanged();
    }

    void GameWorld::setLevels(std::vector<map::Level> levels) {
        const auto cells = static_cast<std::size_t>(gridWidth()) * static_cast<std::size_t>(gridHeight());
        m_levels = levels.size() == cells ? std::move(levels) : std::vector<map::Level> {};
        ++m_terrainRevision;
    }

    map::Level GameWorld::levelAt(const model::Vector2D& position) const {
        const auto cell = m_gridTransform.worldToGrid(position);
        if (m_levels.empty() || cell.x < 0 || cell.y < 0 || cell.x >= gridWidth() || cell.y >= gridHeight()) {
            return map::Level::Low;
        }
        return m_levels[static_cast<std::size_t>(cell.y) * static_cast<std::size_t>(gridWidth()) +
                        static_cast<std::size_t>(cell.x)];
    }

    bool GameWorld::isOutOfSightAbove(const model::Unit& viewer, const model::IGameElement& target) const {
        if (m_levels.empty() || viewer.isFlying() || levelAt(target.getPosition()) != map::Level::High ||
            levelAt(viewer.getPosition()) != map::Level::Low) {
            return false;
        }
        const auto cell = m_gridTransform.worldToGrid(target.getPosition());
        return fog(viewer.getTeamId()).get(cell.x, cell.y) != map::FogOfWar::State::Visible;
    }

    void GameWorld::setScenery(map::Scenery scenery) {
        m_scenery = std::move(scenery);
        ++m_terrainRevision;
    }

    void GameWorld::rebuildTerrainRegions() {
        // Every terrain change ends here, so the view cannot miss one.
        ++m_terrainRevision;
        const int w = gridWidth();
        const int h = gridHeight();
        m_terrainRegions.assign(static_cast<std::size_t>(w) * static_cast<std::size_t>(h), 0);
        const auto indexOf = [w](const path::GridPos cell) {
            return static_cast<std::size_t>(cell.y) * static_cast<std::size_t>(w) +
                   static_cast<std::size_t>(cell.x);
        };

        int region = 0;
        std::vector<path::GridPos> open;
        const auto visit = [&](const path::GridPos cell) {
            if (!isTileBlocked(cell.x, cell.y) && m_terrainRegions[indexOf(cell)] == 0) {
                m_terrainRegions[indexOf(cell)] = region;
                open.push_back(cell);
            }
        };
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                if (isTileBlocked(x, y) || m_terrainRegions[indexOf({ x, y })] != 0) {
                    continue;
                }
                ++region;
                visit({ x, y });
                while (!open.empty()) {
                    const auto cell = open.back();
                    open.pop_back();
                    // Sideways only: a diagonal step needs both tiles beside it free.
                    visit({ cell.x + 1, cell.y });
                    visit({ cell.x - 1, cell.y });
                    visit({ cell.x, cell.y + 1 });
                    visit({ cell.x, cell.y - 1 });
                }
            }
        }
    }

    bool GameWorld::isAlive(const ecs::EntityId id) const {
        if (!m_entities.isAlive(id)) {
            return false;
        }
        const auto it = m_entityByIndex.find(id.index);
        if (it == m_entityByIndex.end()) {
            return false;
        }
        const auto element = it->second.lock();
        return element && element->getAction() != model::ActionType::Dead;
    }

    std::shared_ptr<model::IGameElement> GameWorld::resolve(const ecs::EntityId id) const {
        if (!m_entities.isAlive(id)) {
            return nullptr;
        }
        const auto it = m_entityByIndex.find(id.index);
        return it == m_entityByIndex.end() ? nullptr : it->second.lock();
    }

    const Pacts& GameWorld::pacts(const int playerId) const {
        static const Pacts kNone {};
        const auto found = m_pacts.find(playerId);
        return found == m_pacts.end() ? kNone : found->second;
    }

    const Research& GameWorld::research(const int playerId) const {
        static const Research kNone {};
        const auto found = m_research.find(playerId);
        return found == m_research.end() ? kNone : found->second;
    }

    const Remains* GameWorld::findRemains(const std::uint32_t id) const {
        const auto found = std::ranges::find(m_remains, id, &Remains::id);
        return found == m_remains.end() ? nullptr : &*found;
    }

    bool GameWorld::takeRemains(const std::uint32_t id) {
        return std::erase_if(m_remains, [id](const Remains& one) { return one.id == id; }) > 0;
    }

    void GameWorld::ageRemains() {
        for (auto& one : m_remains) --one.ticksLeft;
        std::erase_if(m_remains, [](const Remains& one) { return one.ticksLeft <= 0; });
    }

    void GameWorld::restoreRemains(std::vector<Remains> remains, const std::uint32_t nextId) {
        m_remains = std::move(remains);
        m_nextRemainsId = nextId;
    }

    void GameWorld::pruneDeadEntities() {
        bool anyRemoved = false;
        for (const auto& element : m_elements) {
            const auto gameElement = std::dynamic_pointer_cast<model::IGameElement>(element);
            if (!gameElement) {
                continue;
            }
            const ecs::EntityId id = gameElement->entityId();
            if (m_entities.isAlive(id) &&
                gameElement->getAction() == model::ActionType::Dead) {
                // A spirit that went into another one is not lost.
                const auto unit = std::dynamic_pointer_cast<model::Unit>(element);
                const bool died = unit && !unit->isAbsorbed();
                // One that was raised for a moment only is no loss.
                if (m_gameResult == GameResult::InProgress && died && !unit->has(data::UnitTag::Summoned)) {
                    ++m_record.players[gameElement->getTeamId()].unitsLost;
                }
                if (m_remainsMatter && died && unit->leavesRemains()) {
                    const float seconds = data::DataRegistry::global().remainsRule().seconds;
                    m_remains.push_back({ m_nextRemainsId++, unit->getPosition(),
                                          static_cast<int>(seconds * sim::kLogicTickHz) });
                }
                m_entities.destroy(id);
                m_entityByIndex.erase(id.index);
                anyRemoved = true;
            }
        }
        // The dead free the cells they stood on. Refresh the lookup grids and the path
        // cache at once, so that units stop routing around them, and so that the next
        // tick finds the same grids as after loading a save made now.
        if (anyRemoved) {
            onCollisionChanged();
        }
    }

    int GameWorld::gridWidth() const noexcept {
        return m_tileMap->width;
    }

    int GameWorld::gridHeight() const noexcept {
        return m_tileMap->height;
    }

    bool GameWorld::isTileBlocked(int x, int y) const noexcept {
        if (x < 0 || y < 0 || x >= gridWidth() || y >= gridHeight()) {
            return true;
        }

        return m_tileMap->getMoveCost(x, y) == 0;
    }

    float GameWorld::tileMoveCost(int x, int y) const noexcept {
        if (x < 0 || y < 0 || x >= gridWidth() || y >= gridHeight()) {
            return 0.0f;
        }

        return static_cast<float>(m_tileMap->getMoveCost(x, y));
    }

    int GameWorld::terrainRegion(const int x, const int y) const noexcept {
        if (isTileBlocked(x, y)) {
            return 0;
        }
        return m_terrainRegions[static_cast<std::size_t>(y) * static_cast<std::size_t>(gridWidth()) +
                                static_cast<std::size_t>(x)];
    }

    void GameWorld::rebuildStructureOccupancy() {
        const int w = gridWidth();
        const int h = gridHeight();
        m_structureOccupancy.assign(static_cast<std::size_t>(w) * h, 0u);
        m_structurePathBlocking.assign(static_cast<std::size_t>(w) * h, 0u);
        if (w <= 0 || h <= 0) return;

        const auto markCells = [&](std::vector<std::uint8_t>& grid,
                                   const int originX,
                                   const int originY,
                                   const int fw,
                                   const int fh) {
            for (int dy = 0; dy < fh; ++dy) {
                const int gy = originY + dy;
                if (gy < 0 || gy >= h) continue;
                for (int dx = 0; dx < fw; ++dx) {
                    const int gx = originX + dx;
                    if (gx < 0 || gx >= w) continue;
                    grid[static_cast<std::size_t>(gy) * w + gx] = 1u;
                }
            }
        };

        const auto mark = [&](const model::Vector2D& pos, const int fw, const int fh) {
            const auto cell = m_gridTransform.worldToGrid(pos);
            const int originX = cell.x - fw / 2;
            const int originY = cell.y - fh / 2;
            markCells(m_structureOccupancy, originX, originY, fw, fh);

            // Paths go through the middles of cells, so those are what has to keep away. Measured from the walls and
            // not from the cells: a building of a map may stand anywhere.
            const auto tile = sim::Fixed::fromFloat(m_gridTransform.tileSize > 0.0f ? m_gridTransform.tileSize : 1.0f);
            const auto half = tile / sim::Fixed::fromInt(2);
            const auto away = sim::Fixed::fromFloat(kPathingAgentRadius + kStructurePathClearancePadding);
            const auto isNear = [&](const int index, const float middle, const int cells) {
                const auto from = tile * sim::Fixed::fromInt(index) + half - sim::Fixed::fromFloat(middle);
                return from.abs() < half * sim::Fixed::fromInt(cells) + away;
            };
            const int reach = (away / tile).toInt() + 2;
            for (int gy = std::max(0, originY - reach); gy < std::min(h, originY + fh + reach); ++gy) {
                if (!isNear(gy, pos.y, fh)) continue;
                for (int gx = std::max(0, originX - reach); gx < std::min(w, originX + fw + reach); ++gx) {
                    if (isNear(gx, pos.x, fw)) m_structurePathBlocking[static_cast<std::size_t>(gy) * w + gx] = 1u;
                }
            }
            markCells(m_structurePathBlocking, originX, originY, fw, fh);
        };

        // Static structures (buildings, resource nodes) occupy their whole footprint
        // so pathfinding routes around them instead of cutting through.
        for (const auto& element : m_elements) {
            const auto gameElement = std::dynamic_pointer_cast<model::IGameElement>(element);
            if (!gameElement || gameElement->getAction() == model::ActionType::Dead) {
                continue;
            }
            if (const auto building = std::dynamic_pointer_cast<model::Building>(element)) {
                const auto& data = data::DataRegistry::global().buildingOrDefault(building->typeId());
                mark(building->getPosition(), data.footprintWidth, data.footprintHeight);
            } else if (const auto resource = std::dynamic_pointer_cast<model::ResourceNode>(element)) {
                const auto& data = data::DataRegistry::global().resource(resource->type());
                mark(resource->getPosition(), data.footprintWidth, data.footprintHeight);
            }
        }
    }

    bool GameWorld::isStructureCellOccupied(int x, int y) const noexcept {
        const int w = gridWidth();
        if (x < 0 || y < 0 || x >= w || y >= gridHeight()) {
            return true;
        }

        // Multi-tile structures: O(1) lookup in the cached footprint grid.
        const auto idx = static_cast<std::size_t>(y) * w + x;
        return idx < m_structureOccupancy.size() && m_structureOccupancy[idx];
    }

    bool GameWorld::isStructurePathBlocked(int x, int y) const noexcept {
        const int w = gridWidth();
        if (x < 0 || y < 0 || x >= w || y >= gridHeight()) {
            return true;
        }

        // Pathfinding uses the footprint inflated by a moving unit's radius. This
        // keeps path centers from grazing through building/resource edges.
        const auto idx = static_cast<std::size_t>(y) * w + x;
        return idx < m_structurePathBlocking.size() && m_structurePathBlocking[idx];
    }

    void GameWorld::rebuildUnitOccupancy() {
        const int w = gridWidth();
        const int h = gridHeight();
        m_unitOccupancy.assign(static_cast<std::size_t>(w) * h, 0u);
        if (w <= 0 || h <= 0) return;

        for (const auto& element : m_elements) {
            const auto unit = std::dynamic_pointer_cast<model::Unit>(element);
            if (!unit || unit->isFlying() || unit->getAction() == model::ActionType::Dead) {
                continue;
            }
            const auto cell = m_gridTransform.worldToGrid(unit->getPosition());
            if (cell.x < 0 || cell.y < 0 || cell.x >= w || cell.y >= h) {
                continue;
            }
            m_unitOccupancy[static_cast<std::size_t>(cell.y) * w + cell.x] = 1u;
        }
    }

    bool GameWorld::isUnitCellOccupied(int x, int y) const noexcept {
        const int w = gridWidth();
        if (x < 0 || y < 0 || x >= w || y >= gridHeight()) {
            return true;
        }

        const auto idx = static_cast<std::size_t>(y) * w + x;
        return idx < m_unitOccupancy.size() && m_unitOccupancy[idx];
    }

    bool GameWorld::isCellOccupied(int x, int y) const noexcept {
        return isStructureCellOccupied(x, y) || isUnitCellOccupied(x, y);
    }

    uint64_t GameWorld::collisionVersion() const noexcept {
        return m_collisionVersion;
    }

    const path::IGridQuery& GameWorld::gridQuery() const noexcept {
        return *m_gridQuery;
    }

    const GridTransform& GameWorld::gridTransform() const noexcept {
        return m_gridTransform;
    }

    const std::vector<std::shared_ptr<model::IElement>>& GameWorld::getElements() const {
        return m_elements;
    }

    const model::PlayerResourceState& GameWorld::playerResources(const int playerId) const {
        if (const auto it = m_playerResources.find(playerId); it != m_playerResources.end()) {
            return it->second;
        }

        static const model::PlayerResourceState emptyResources {};
        return emptyResources;
    }

    void GameWorld::setPlayerResources(const int playerId, const model::PlayerResourceState& resources) {
        m_playerResources[playerId] = resources;
    }

    void GameWorld::setGameResult(const GameResult result, const bool buildingFell) {
        if (m_gameResult == GameResult::InProgress && result != GameResult::InProgress) {
            m_record.endTick = m_currentTick;
            m_record.endedByFall = buildingFell;
            sampleArmies();
        }
        m_gameResult = result;
    }

    void GameWorld::recordGathered(const int playerId, const int gold, const int mana) {
        if (m_gameResult != GameResult::InProgress) return;
        auto& record = m_record.players[playerId];
        record.goldGathered += gold;
        record.manaGathered += mana;
    }

    void GameWorld::recordWasted(const int playerId, const int gold, const int mana) {
        if (m_gameResult != GameResult::InProgress) return;
        auto& record = m_record.players[playerId];
        record.goldWasted += gold;
        record.manaWasted += mana;
    }

    void GameWorld::recordArmies() {
        // The first tick of a match is 1.
        if (m_gameResult == GameResult::InProgress && (m_currentTick - 1) % kArmySampleTicks == 0) sampleArmies();
    }

    void GameWorld::sampleArmies() {
        for (const auto& slot : m_players) {
            m_record.army[slot.id].push_back(playerResources(slot.id).army);
        }
    }

    void GameWorld::recordTrained(const int playerId) {
        if (m_gameResult == GameResult::InProgress) ++m_record.players[playerId].unitsTrained;
    }

    manager::PathManager& GameWorld::path() {
        return *m_pathManager;
    }

    const manager::PathManager& GameWorld::path() const {
        return *m_pathManager;
    }

    void GameWorld::onCollisionChanged() {
        ++m_collisionVersion;
        rebuildStructureOccupancy();
        rebuildUnitOccupancy();
        m_pathManager->bumpCollisionVersion();
    }
}
