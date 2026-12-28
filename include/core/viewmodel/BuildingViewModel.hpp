#pragma once
#include <memory>
#include <string>
#include "core/model/IViewModel.hpp"
#include "core/model/Building.hpp"
#include "core/viewmodel/HitFlash.hpp"

namespace rts::core::viewmodel {

    // The key in data/animations.json of the picture of a building, in the colour of its owner.
    std::string buildingSpriteKey(const model::Building& building);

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
