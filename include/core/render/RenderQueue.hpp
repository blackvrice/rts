//
// Created by black on 25. 12. 27..
//
// render/RenderQueue.hpp
#pragma once
#include <vector>
#include <algorithm>
#include "RenderCommand.hpp"

namespace rts::core::render {

    class RenderQueue {
    public:
        using Container = std::vector<RenderCommand>;

        void clear() {
            m_commands.clear();
        }

        void reserve(size_t count) {
            m_commands.reserve(count);
        }

        void push(RenderCommand& cmd) {
            m_commands.emplace_back(std::move(cmd));
        }

        template<typename T>
        void emplace(RenderLayer layer, int z, T&& data, float depth = 0.0f) {
            m_commands.push_back(RenderCommand{
                layer,
                z,
                std::forward<T>(data),
                depth
            });
        }

        // By layer, then zOrder, then depth. Commands of one depth keep their place, or units that overlap
        // would swap from frame to frame.
        void sort() {
            std::stable_sort(
                m_commands.begin(),
                m_commands.end(),
                [](const RenderCommand& a, const RenderCommand& b) {
                    if (a.layer != b.layer)
                        return a.layer < b.layer;
                    if (a.zOrder != b.zOrder)
                        return a.zOrder < b.zOrder;
                    return a.depth < b.depth;
                }
            );
        }

        // Lets the caller change every command from this one on.
        template<typename F>
        void changeFrom(const std::size_t first, F&& change) {
            for (std::size_t i = first; i < m_commands.size(); ++i) change(m_commands[i]);
        }

        const Container& commands() const {
            return m_commands;
        }

    private:
        Container m_commands;
    };

} // namespace rts::render
