#pragma once
#include <memory>
#include <string>
#include <string_view>
#include "core/model/IViewModel.hpp"
#include "core/data/DataRegistry.hpp"
#include "core/model/Building.hpp"
#include "core/render/RenderCommand.hpp"
#include "core/viewmodel/HitFlash.hpp"

namespace rts::core::viewmodel {

    // The key in data/animations.json of the picture of a building, in the colour of its owner.
    std::string buildingSpriteKey(const model::Building& building);
    // The picture of a stage ("site" or "ruin") that all buildings of a race and size share.
    // Null when there is none.
    const data::SpriteClip* buildingStageSprite(std::string_view stage, type::TypeId building, int teamId);
    // `share` of the clip's rows, standing on its ground line. The bottom ones: it is still growing.
    // The top ones: it has sunk into the ground.
    render::DrawSprite partOfBuilding(const data::SpriteClip& clip, model::Vector2D position, float share, bool top);

    class BuildingViewModel : public IViewModel {
    public:
        explicit BuildingViewModel(std::shared_ptr<model::Building> building);

        bool expired() const override;
        const void* modelPtr() const override;
        void buildRenderCommands(render::RenderQueue& out) const override;

        void update(const ViewSyncContext& ctx) override;
        bool visible() const override { return m_visible; }
        void setVisible(bool v) override { m_visible = v; }
        const char* name() const override { return "Building"; }

    private:
        std::shared_ptr<model::Building> m_building;
        HitFlash m_flash {};
        bool m_visible = true;
    };

}
