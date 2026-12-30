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
    // The picture of a stage ("site" or "ruin") of a building. Those of a race and size share it, each in its own scale.
    // Null when there is none.
    const data::SpriteClip* buildingStageSprite(std::string_view stage, type::TypeId building, int teamId);
    // Who stands exactly beside a building or a pile is drawn over it.
    inline constexpr float kGivesWay = 0.5f;

    // The whole picture of something that stands at `position`. The place where a building is to go shows the same one.
    render::DrawSprite pictureOf(const data::SpriteClip& clip, model::Vector2D position);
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
