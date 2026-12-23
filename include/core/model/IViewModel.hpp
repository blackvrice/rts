//
// Created by black on 26. 1. 6..
//

#pragma once

#include <string>
#include <core/render/RenderQueue.hpp>
#include <core/viewmodel/ViewSyncContext.hpp>

namespace rts::core::viewmodel {

    class IViewModel {
    public:
        virtual ~IViewModel() = default;

        // 🔄 프레임 갱신. ctx 는 "지금 몇 번째 틱을 그리는 중이고 그 틱이 끝난 뒤
        // 얼마나 흘렀는가"다. 움직이지 않는 ViewModel 은 무시하면 된다.
        virtual void update(const ViewSyncContext& ctx) = 0;

        // 👁 표시
        virtual bool visible() const = 0;
        virtual void setVisible(bool v) = 0;

        // 🆔 디버그 / 식별
        virtual const char* name() const = 0;

        // 🧹 정리 가능 여부
        virtual bool expired() const = 0;
        // 🔥 핵심: 어떤 Model을 바라보는 ViewModel인가?
        virtual const void* modelPtr() const = 0;

        virtual void buildRenderCommands(render::RenderQueue& out) const = 0;
    };

}