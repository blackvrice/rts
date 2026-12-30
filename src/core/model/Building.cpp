#include <algorithm>
#include <memory>
#include "core/model/Building.hpp"
#include "core/data/DataRegistry.hpp"

namespace rts::core::model {

    float Building::currentTrainTime() const {
        if (m_trainQueue.empty()) return 0.f;
        const auto& registry = ::rts::core::data::DataRegistry::global();
        if (const auto* step = registry.researchStep(m_trainQueue.front())) return step->seconds;
        const auto& unit = registry.unitOrDefault(m_trainQueue.front());
        return unit.convertsFrom.valid() ? registry.unitOrDefault(unit.convertsFrom).buildTimeSeconds
                                         : unit.buildTimeSeconds;
    }

    Building::Building(const type::TypeId typeId, Vector2D pos, int teamId)
        : m_typeId(typeId)
        , m_position(pos)
        , m_maxHp(::rts::core::data::DataRegistry::global().buildingOrDefault(typeId).maxHp)
        , m_hp(m_maxHp)
        , m_teamId(teamId) {}

    Building::Building(BuildingType type, Vector2D pos, int teamId)
        : Building(::rts::core::data::DataRegistry::global().typeIdFor(type), pos, teamId) {}

    ActionType Building::getAction() const {
        if (m_hp <= 0.f) return ActionType::Dead;
        if (!m_completed) return ActionType::Build;
        return m_trainQueue.empty() ? ActionType::Idle : ActionType::Build;
    }

    std::string Building::displayName() const {
        return ::rts::core::data::DataRegistry::global().buildingOrDefault(m_typeId).displayName;
    }

    bool Building::isDropOff() const noexcept {
        return m_completed && ::rts::core::data::DataRegistry::global().buildingOrDefault(m_typeId).isDropOff;
    }

    bool Building::isMainBuilding() const noexcept {
        return ::rts::core::data::DataRegistry::global().buildingOrDefault(m_typeId).isMainBuilding;
    }

    bool Building::producesArmy() const noexcept {
        const auto& registry = ::rts::core::data::DataRegistry::global();
        return registry.producesArmy(registry.buildingOrDefault(m_typeId));
    }

    bool Building::producesGatherers() const noexcept {
        const auto& registry = ::rts::core::data::DataRegistry::global();
        return std::ranges::any_of(registry.buildingOrDefault(m_typeId).produces, [&registry](const type::TypeId unit) {
            return registry.unitOrDefault(unit).canGather;
        });
    }

    float Building::sufferBlow(const core::data::Blow& blow, int) {
        const auto* kind = blow.special ? ::rts::core::data::DataRegistry::global().unit(blow.kind) : nullptr;
        return kind ? kind->breach.bonus : 0.0f;
    }

    core::data::ArmorType Building::armorType() const {
        return ::rts::core::data::DataRegistry::global().buildingOrDefault(m_typeId).armorType;
    }

    void Building::beginConstruction(float buildTimeSeconds, float startHp) {
        m_completed = false;
        m_buildTime = buildTimeSeconds > 0.f ? buildTimeSeconds : 1.f;
        m_buildProgress = 0.f;
        m_hp = std::max(1.f, startHp);
        m_trainQueue.clear();
        m_trainTimer = 0.f;
    }

    bool Building::advanceConstruction(float dt) {
        if (m_completed) return false;

        m_buildProgress += dt;
        // Health ramps with progress so a half-built structure shows partial HP.
        const float t = std::min(1.f, m_buildProgress / m_buildTime);
        m_hp = std::max(m_hp, t * m_maxHp);

        if (m_buildProgress >= m_buildTime) {
            m_completed = true;
            m_buildProgress = m_buildTime;
            m_hp = m_maxHp;
            return true;
        }
        return false;
    }

    float Building::buildProgress01() const noexcept {
        if (m_completed) return 1.f;
        if (m_buildTime <= 0.f) return 0.f;
        return std::min(1.f, m_buildProgress / m_buildTime);
    }

    void Building::takeDamage(float amount, IGameElement*) {
        if (m_hp <= 0.f) return;
        if (amount <= 0.f) return;
        m_hp = std::max(0.f, m_hp - amount);
        m_mend.calmTicks = 0;
    }

    bool Building::trainUnit(const type::TypeId unit) {
        if (static_cast<int>(m_trainQueue.size()) >= kMaxTrainQueue) return false;
        m_trainQueue.push_back(unit);
        return true;
    }

    std::optional<type::TypeId> Building::cancelLastTrain() {
        if (m_trainQueue.empty()) return std::nullopt;
        const type::TypeId cancelled = m_trainQueue.back();
        m_trainQueue.pop_back();
        // Resetting the timer when the in-progress item was cancelled keeps the next
        // queued unit from inheriting partial progress.
        if (m_trainQueue.empty()) m_trainTimer = 0.f;
        return cancelled;
    }

    std::vector<type::TypeId> Building::takeResearch() {
        std::vector<type::TypeId> steps;
        std::erase_if(m_trainQueue, [&steps](const type::TypeId one) {
            const bool isStep = ::rts::core::data::DataRegistry::global().researchStep(one) != nullptr;
            if (isStep) steps.push_back(one);
            return isStep;
        });
        return steps;
    }

    bool Building::isResearching() const {
        return !m_trainQueue.empty() &&
               ::rts::core::data::DataRegistry::global().researchStep(m_trainQueue.front()) != nullptr;
    }

    bool Building::hurryTraining(const float share) {
        const float whole = currentTrainTime();
        if (isResearching() || m_hurried || m_trainTimer <= 0.f || m_trainTimer + whole * share >= whole) return false;
        m_trainTimer += whole * share;
        m_hurried = true;
        return true;
    }

    bool Building::hasFreeSlot() const noexcept {
        const int slots = ::rts::core::data::DataRegistry::global().buildingOrDefault(m_typeId).trainSlots;
        return m_trainees + (m_trainTimer > 0.f ? 1 : 0) < slots;
    }

    void Building::setUnitSpawnFn(UnitSpawnFn fn) {
        m_spawnFn = std::move(fn);
    }

    type::TypeId Building::trainQueueAt(int i) const noexcept {
        if (i < 0 || i >= static_cast<int>(m_trainQueue.size())) return {};
        return m_trainQueue[static_cast<std::size_t>(i)];
    }

    float Building::trainProgress() const noexcept {
        const float trainTime = currentTrainTime();
        if (m_trainQueue.empty() || trainTime <= 0.f) return 0.f;
        return m_trainTimer / trainTime;
    }

    float Building::trainTimeLeft() const noexcept {
        return m_trainQueue.empty() ? 0.f : std::max(0.f, currentTrainTime() - m_trainTimer);
    }

    Building::RuntimeState Building::runtimeState() const {
        return RuntimeState {
            .trainQueue = std::vector<type::TypeId>(m_trainQueue.begin(), m_trainQueue.end()),
            .trainTimer = m_trainTimer,
            .rally = m_rally,
            .completed = m_completed,
            .buildTime = m_buildTime,
            .buildProgress = m_buildProgress,
            .autoRepair = m_autoRepair,
            .hurried = m_hurried,
            .mend = m_mend
        };
    }

    void Building::restoreRuntimeState(const RuntimeState& state) {
        m_trainQueue = std::deque<type::TypeId>(state.trainQueue.begin(), state.trainQueue.end());
        m_trainTimer = std::max(0.0f, state.trainTimer);
        m_rally = state.rally;
        m_completed = state.completed;
        m_autoRepair = state.autoRepair;
        m_hurried = state.hurried;
        m_mend = state.mend;
        m_buildTime = std::max(0.0f, state.buildTime);
        m_buildProgress = std::max(0.0f, state.buildProgress);
        if (!m_completed && m_buildTime <= 0.0f) {
            m_buildTime = 1.0f;
        }
        if (!m_completed && m_buildProgress > m_buildTime) {
            m_buildProgress = m_buildTime;
        }
        if (!m_completed) {
            m_trainQueue.clear();
            m_trainTimer = 0.0f;
        }
    }

    void Building::tick(float dt) {
        // Construction progress is driven by workers (advanceConstruction), not the
        // building's own tick. An incomplete building cannot train.
        if (m_hp <= 0.f || !m_completed || m_trainQueue.empty()) return;
        if (m_trainTimer <= 0.f && !hasFreeSlot()) return;

        m_trainTimer += dt;
        if (m_trainTimer >= currentTrainTime()) {
            m_trainTimer = 0.f;
            m_hurried = false;
            const type::TypeId spawned = m_trainQueue.front();
            m_trainQueue.pop_front();
            if (m_spawnFn) {
                m_spawnFn(spawned, *this);
            }
        }
    }

} // namespace rts::core::model
